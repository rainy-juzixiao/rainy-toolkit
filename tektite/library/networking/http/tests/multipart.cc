/*
 * Copyright 2027 rainy-juzixiao
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/container/optional.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/fields.hpp>
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/server.hpp>
#include <system_error>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::collections::vector;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::utility::move;

    struct captured_part {
        string name;
        rainy::core::container::optional<string> filename;
        string content_type;
        string data;
    };

    using captured_parts = vector<captured_part>;

    struct collect_result {
        captured_parts parts;
        std::size_t sink_calls{0};
        std::size_t max_chunk{0};
        std::size_t begins{0};
        std::size_t ends{0};
        bool ordered{true};
        bool success{false};
        std::error_code error;
    };

    constexpr char large_boundary[] = "----RainyToolkitNet04Boundary7f3a9c2e5b8d1046";
    constexpr std::size_t large_payload_size = 32u * 1024u * 1024u + 4113u;

    rain_fn quoted(string_view value) -> string {
        string out{"\""};
        for (char c: value) {
            if (c == '"' || c == '\\') {
                out.push_back('\\');
            }
            out.push_back(c);
        }
        out.push_back('"');
        return out;
    }

    rain_fn content_type_for(string_view boundary) -> string {
        string out{"multipart/form-data; boundary="};
        out += quoted(boundary);
        return out;
    }

    rain_fn make_body(const captured_parts &parts, string_view boundary) -> string {
        string out;
        string marker{"--"};
        marker.append(boundary.data(), boundary.size());
        for (const auto &part: parts) {
            out += marker;
            out += "\r\nContent-Disposition: form-data; name=";
            out += quoted(part.name);
            if (part.filename) {
                out += "; filename=";
                out += quoted(*part.filename);
            }
            if (!part.content_type.empty()) {
                out += "\r\nContent-Type: ";
                out += part.content_type;
            }
            out += "\r\n\r\n";
            out += part.data;
            out += "\r\n";
        }
        out += marker;
        out += "--\r\n";
        return out;
    }

    rain_fn buffered_request(const string &body, string_view boundary) -> request {
        request_target target;
        target.path("/");
        request outgoing("POST", move(target));
        outgoing.headers({{"Content-Type", content_type_for(boundary)}});
        outgoing.body(body);
        return outgoing;
    }

    rain_fn streaming_request(const string &body, string_view boundary, std::size_t chunk) -> request {
        request_target target;
        target.path("/");
        request outgoing("POST", move(target));
        outgoing.headers({{"Content-Type", content_type_for(boundary)}});
        string bytes = body;
        std::size_t offset = 0;
        std::uint32_t random = 0x1234567u;
        implements::body_access::attach(
            outgoing, [bytes = move(bytes), offset, chunk, random](string &output, std::size_t maximum) mutable -> std::error_code {
                if (offset >= bytes.size()) {
                    return {};
                }
                std::size_t count = chunk;
                if (count == 0) {
                    random = random * 1664525u + 1013904223u;
                    count = 1 + random % 37u;
                }
                if (count > bytes.size() - offset) {
                    count = bytes.size() - offset;
                }
                if (count > maximum) {
                    count = maximum;
                }
                output.append(bytes.data() + offset, count);
                offset += count;
                return {};
            });
        return outgoing;
    }

    rain_fn collect_parts(const request &incoming, const multipart_limits &limits, collect_result &out) -> void {
        out.parts.clear();
        out.sink_calls = 0;
        out.max_chunk = 0;
        out.begins = 0;
        out.ends = 0;
        out.ordered = true;
        out.success = false;
        out.error.clear();
        bool in_part = false;
        const auto result = read_multipart(
            incoming,
            [&](const multipart_part_info &info) -> std::error_code {
                if (in_part) {
                    out.ordered = false;
                }
                in_part = true;
                ++out.begins;
                captured_part part;
                part.name = info.name;
                if (info.filename) {
                    part.filename.emplace(*info.filename);
                }
                part.content_type = info.content_type;
                out.parts.emplace_back(move(part));
                return {};
            },
            [&](string_view bytes) -> std::error_code {
                if (!in_part) {
                    out.ordered = false;
                }
                ++out.sink_calls;
                if (bytes.size() > out.max_chunk) {
                    out.max_chunk = bytes.size();
                }
                out.parts.back().data.append(bytes.data(), bytes.size());
                return {};
            },
            [&]() -> std::error_code {
                if (!in_part) {
                    out.ordered = false;
                }
                in_part = false;
                ++out.ends;
                return {};
            },
            limits);
        out.success = static_cast<bool>(result);
        out.error = result.error();
    }

    rain_fn drain_source(body_source &source, std::size_t maximum, string &output) -> std::error_code {
        output.clear();
        for (;;) {
            string block;
            try {
                const auto error = source(block, maximum);
                if (error) {
                    return error;
                }
            } catch (...) {
                return std::make_error_code(std::errc::io_error);
            }
            if (block.size() > maximum) {
                return std::make_error_code(std::errc::message_size);
            }
            if (block.empty()) {
                return {};
            }
            output.append(block.data(), block.size());
        }
    }

    rain_fn source_from_bytes(const string &bytes, std::size_t chunk) -> body_source {
        return [data = bytes, offset = std::size_t{0}, chunk](string &output, std::size_t maximum) mutable -> std::error_code {
            if (offset >= data.size()) {
                return {};
            }
            std::size_t count = chunk;
            if (count > data.size() - offset) {
                count = data.size() - offset;
            }
            if (count > maximum) {
                count = maximum;
            }
            output.append(data.data() + offset, count);
            offset += count;
            return {};
        };
    }

    rain_fn pattern_byte(std::size_t offset) -> char {
        return static_cast<char>((offset * 131u + (offset >> 8) + 17u) & 0xFFu);
    }

    rain_fn pattern_source(std::size_t total) -> body_source {
        return [total, offset = std::size_t{0}](string &output, std::size_t maximum) mutable -> std::error_code {
            if (offset >= total) {
                return {};
            }
            std::size_t count = 16384;
            if (count > total - offset) {
                count = total - offset;
            }
            if (count > maximum) {
                count = maximum;
            }
            output.resize(count);
            for (std::size_t i = 0; i < count; ++i) {
                output[i] = pattern_byte(offset + i);
            }
            offset += count;
            return {};
        };
    }

    rain_fn payload_hash(std::size_t size) -> std::uint64_t {
        std::uint64_t hash = 14695981039346656037ULL;
        for (std::size_t i = 0; i < size; ++i) {
            hash ^= static_cast<unsigned char>(pattern_byte(i));
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    rain_fn tricky_bytes() -> string {
        string data;
        for (int i = 0; i < 256; ++i) {
            data.push_back(static_cast<char>(i));
        }
        data += "--WriterBoundary";
        data += "\r\n--WriterBoundar";
        data += "X";
        data += "\r\n--WriterBoundar\r";
        data += "tail";
        return data;
    }

    rain_fn writer_expected() -> captured_parts {
        captured_parts expected;
        {
            captured_part part;
            part.name = "field";
            part.data = "value";
            expected.push_back(move(part));
        }
        {
            captured_part part;
            part.name = "field";
            part.filename.emplace("a;\"b.txt");
            part.content_type = "text/plain";
            part.data = "hello\nworld";
            expected.push_back(move(part));
        }
        {
            captured_part part;
            part.name = "empty";
            part.filename.emplace("");
            part.data.clear();
            expected.push_back(move(part));
        }
        {
            captured_part part;
            part.name = "binary";
            part.filename.emplace("b.bin");
            part.content_type = "application/octet-stream";
            part.data = tricky_bytes();
            expected.push_back(move(part));
        }
        return expected;
    }

    rain_fn writer_inputs(const captured_parts &expected, std::size_t chunk, bool empty_sources) -> multipart_part_sources {
        multipart_part_sources inputs;
        for (const auto &part: expected) {
            multipart_part_source input;
            input.info.name = part.name;
            if (part.filename) {
                input.info.filename.emplace(*part.filename);
            }
            input.info.content_type = part.content_type;
            if (!empty_sources) {
                input.source = source_from_bytes(part.data, chunk);
            }
            inputs.emplace_back(move(input));
        }
        return inputs;
    }

    rain_fn buffered_form_parts(const captured_parts &parts) -> form_parts {
        form_parts result;
        for (const auto &part: parts) {
            form_part copy;
            copy.name = part.name;
            if (part.filename) {
                copy.filename.emplace(*part.filename);
            }
            copy.content_type = part.content_type;
            copy.data = part.data;
            result.push_back(move(copy));
        }
        return result;
    }

    class network_fixture {
    public:
        explicit network_fixture(server_options options) : server_(move(options)) {
        }

        ~network_fixture() {
            server_.stop();
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        rain_fn start() -> void {
            REQUIRE_FALSE(server_.bind({"127.0.0.1", 0}));
            const auto port = server_.local_address().port;
            REQUIRE(port != 0);
            char digits[6];
            const auto text = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            url = "http://127.0.0.1:";
            url.append(digits, static_cast<std::size_t>(text.ptr - digits));
            worker_.start([this] { server_.serve(); });
        }

        server server_;
        string url;

    private:
        rainy::foundation::concurrency::thread worker_;
    };

    rain_fn protocol_for(bool h2) -> protocol_policy {
        return h2 ? protocol_policy::http_2_only : protocol_policy::http_1_1_only;
    }
}

TEST_CASE("multipart streaming reader parses metadata, duplicates, empty parts and binary data", "[multipart]") {
    const string boundary = "Test Boundary";
    captured_parts expected;
    {
        captured_part part;
        part.name = "field";
        part.data = "value";
        expected.push_back(move(part));
    }
    {
        captured_part part;
        part.name = "field";
        part.data = "second";
        expected.push_back(move(part));
    }
    {
        captured_part part;
        part.name = "empty";
        part.filename.emplace("empty.bin");
        part.content_type = "application/octet-stream";
        expected.push_back(move(part));
    }
    {
        captured_part part;
        part.name = "empty-field";
        expected.push_back(move(part));
    }
    {
        captured_part part;
        part.name = "binary";
        part.filename.emplace("data.bin");
        part.content_type = "application/octet-stream";
        for (int i = 0; i < 256; ++i) {
            part.data.push_back(static_cast<char>(i));
        }
        part.data += "--Test Boundary";
        part.data += "\r\n--Test BoundarX";
        part.data += "\r\n--Test BoundaryX";
        part.data += "\r\n--Test Boundary-";
        part.data += "\r\n--Test Boundary\r";
        part.data += "tail";
        expected.push_back(move(part));
    }
    {
        captured_part part;
        part.name = "path-file";
        part.filename.emplace("../not-written.bin");
        part.content_type = "application/octet-stream";
        part.data = "metadata only";
        expected.push_back(move(part));
    }
    {
        captured_part part;
        part.name = "nested";
        part.content_type = "multipart/mixed; boundary=inner";
        part.data = "--inner\r\nContent-Disposition: form-data; name=\"x\"\r\n\r\nvalue\r\n--inner--\r\n";
        expected.push_back(move(part));
    }
    const string body = make_body(expected, boundary);
    string type = "multipart/form-data; charset=utf-8; boundary=";
    type += quoted(boundary);
    int mode = 0;
    SECTION("buffered body") {
        mode = 0;
    }
    SECTION("one byte source chunks") {
        mode = 1;
    }
    SECTION("pseudo random source chunks") {
        mode = 2;
    }
    SECTION("single source chunk") {
        mode = 3;
    }
    request incoming;
    if (mode == 0) {
        incoming = buffered_request(body, boundary);
    } else {
        incoming = streaming_request(body, boundary, mode == 1 ? 1 : (mode == 2 ? 0 : body.size()));
    }
    incoming.headers({{"Content-Type", type}});
    collect_result got;
    collect_parts(incoming, multipart_limits{}, got);
    REQUIRE(got.success);
    CHECK_FALSE(got.error);
    CHECK(got.ordered);
    CHECK(got.begins == expected.size());
    CHECK(got.ends == expected.size());
    CHECK(got.sink_calls > 0);
    REQUIRE(got.parts.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        CHECK(got.parts[i].name == expected[i].name);
        CHECK(got.parts[i].filename.has_value() == expected[i].filename.has_value());
        if (expected[i].filename) {
            CHECK(*got.parts[i].filename == *expected[i].filename);
        }
        CHECK(got.parts[i].content_type == expected[i].content_type);
        CHECK(got.parts[i].data == expected[i].data);
    }
}

TEST_CASE("multipart streaming reader keeps boundary prefixes and false delimiters as data", "[multipart]") {
    const string boundary = "Boundary";
    string tricky = "alpha";
    tricky += "--Boundary";
    tricky += "\r\n--Boundar";
    tricky += "\r\n--BoundaryX";
    tricky += "\r\n--Boundary-";
    tricky += "\r\n--Boundary\r";
    tricky += "\r\n--Boundary--X";
    tricky += "\r\n--Boundary--\r";
    tricky += "\r\n";
    captured_parts parts;
    {
        captured_part part;
        part.name = "tricky";
        part.data = tricky;
        parts.push_back(move(part));
    }
    const string body = make_body(parts, boundary);
    int mode = 0;
    SECTION("buffered body") {
        mode = 0;
    }
    SECTION("one byte source chunks") {
        mode = 1;
    }
    SECTION("pseudo random source chunks") {
        mode = 2;
    }
    request incoming = mode == 0 ? buffered_request(body, boundary) : streaming_request(body, boundary, mode == 1 ? 1 : 0);
    collect_result got;
    collect_parts(incoming, multipart_limits{}, got);
    REQUIRE(got.success);
    REQUIRE(got.parts.size() == 1);
    CHECK(got.parts[0].data == tricky);
}

TEST_CASE("multipart streaming handles a full length boundary at EOF and an optional epilogue", "[multipart]") {
    const string boundary(70, 'b');
    const string prefix = "--" + boundary + "\r\nContent-Disposition: form-data; name=\"field\"\r\n\r\n";
    const string payload = "before\r\n--" + boundary + "-X";
    const string body = prefix + payload + "\r\n--" + boundary + "--";
    for (const auto suffix: {"", "\r\n", "\r\nepilogue"}) {
        const string wire = body + suffix;
        std::error_code error;
        const auto buffered = parse_multipart(wire, content_type_for(boundary), error);
        REQUIRE_FALSE(error);
        REQUIRE(buffered.size() == 1);
        REQUIRE(buffered[0].data == payload);

        collect_result got;
        collect_parts(streaming_request(wire, boundary, 1), multipart_limits{}, got);
        REQUIRE(got.success);
        REQUIRE(got.parts.size() == 1);
        CHECK(got.parts[0].data == buffered[0].data);
        CHECK(got.ends == 1);
    }
}

TEST_CASE("multipart streaming reader rejects invalid content types, framing and headers", "[multipart]") {
    const string boundary = "B";
    captured_parts one;
    {
        captured_part part;
        part.name = "a";
        part.data = "x";
        one.push_back(move(part));
    }
    const string valid = make_body(one, boundary);
    SECTION("content type") {
        vector<string> types;
        types.emplace_back("");
        types.emplace_back("text/plain");
        types.emplace_back("multipart/form-data");
        types.emplace_back("multipart/mixed; boundary=B");
        types.emplace_back("multipart/form-data; boundary=");
        types.emplace_back("multipart/form-data; boundary=\"\"");
        types.emplace_back("multipart/form-data; boundary=\"a b \"");
        types.emplace_back("multipart/form-data; boundary=\"a;b\"");
        types.emplace_back("multipart/form-data; boundary=plain boundary");
        string too_long = "multipart/form-data; boundary=";
        too_long.append(71, 'b');
        types.push_back(move(too_long));
        for (const auto &type: types) {
            request incoming;
            request_target target;
            target.path("/");
            incoming = request("POST", move(target));
            incoming.headers({{"Content-Type", type}});
            incoming.body(valid);
            collect_result got;
            collect_parts(incoming, multipart_limits{}, got);
            CHECK(got.error == std::errc::invalid_argument);
            CHECK_FALSE(got.success);
        }
    }
    SECTION("framing") {
        const string marker = "--B";
        const string headers = "Content-Disposition: form-data; name=\"a\"\r\n\r\n";
        vector<string> bodies;
        bodies.emplace_back("");
        bodies.emplace_back("x" + marker);
        bodies.emplace_back(marker);
        bodies.emplace_back(marker + "\r");
        bodies.emplace_back(marker + "-");
        bodies.emplace_back(marker + "--X");
        bodies.emplace_back(marker + "\r\n");
        bodies.emplace_back(marker + "\r\n" + headers);
        bodies.emplace_back(marker + "\r\n" + headers + "data");
        bodies.emplace_back(marker + "\r\n" + headers + "data\r\n--B-X");
        bodies.emplace_back(marker + "\r\n" + headers + "data\r\n--B--X");
        bodies.emplace_back(marker + "\r\n" + headers + "data\r\n--B-");
        bodies.emplace_back(marker + "\r\n" + headers + "data\r\n--B\r\n");
        for (const auto &body: bodies) {
            collect_result got;
            collect_parts(buffered_request(body, boundary), multipart_limits{}, got);
            CHECK(got.error == std::errc::invalid_argument);
            CHECK_FALSE(got.success);
        }
    }
    SECTION("part headers") {
        vector<string> headers;
        headers.emplace_back("X");
        headers.emplace_back("Content-Disposition: attachment; name=\"a\"");
        headers.emplace_back("Content-Disposition: form-data; filename=\"f\"");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"\r\nContent-Disposition: form-data; name=\"b\"");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"; name=\"b\"");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"\r\nBad Header: x");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"\r\nX: a\rb");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"\r\nContent-Type: text/plain\rX");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"\r\nContent-Type: ");
        headers.emplace_back("Content-Disposition: form-data; name=\"a\"\r\nContent-Type: text/plain\r\ncontent-type: text/html");
        for (const auto &header: headers) {
            const string body = "--B\r\n" + header + "\r\n\r\ndata\r\n--B--\r\n";
            collect_result got;
            collect_parts(buffered_request(body, boundary), multipart_limits{}, got);
            CHECK(got.error == std::errc::invalid_argument);
            CHECK_FALSE(got.success);
        }
    }
}

TEST_CASE("multipart streaming reader enforces independent header, part and count limits", "[multipart]") {
    const string boundary = "L";
    captured_part first;
    first.name = "a";
    first.content_type = "text/plain";
    first.data = "12345";
    captured_parts one;
    one.push_back(first);
    const string body = make_body(one, boundary);
    const string header = "Content-Disposition: form-data; name=\"a\"\r\nContent-Type: text/plain";
    SECTION("header size") {
        multipart_limits limits;
        limits.max_header_size = header.size();
        collect_result got;
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.success);
        limits.max_header_size = header.size() - 1;
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.error == std::errc::message_size);
        limits.max_header_size = 0;
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.error == std::errc::message_size);
    }
    SECTION("part size") {
        multipart_limits limits;
        limits.max_part_size = 5;
        collect_result got;
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.success);
        limits.max_part_size = 4;
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.error == std::errc::message_size);
        limits.max_part_size = 5;
        collect_parts(streaming_request(body, boundary, 1), limits, got);
        CHECK(got.success);
        limits.max_part_size = 4;
        collect_parts(streaming_request(body, boundary, 1), limits, got);
        CHECK(got.error == std::errc::message_size);
    }
    SECTION("part count") {
        captured_parts two;
        {
            captured_part part;
            part.name = "a";
            part.data = "1";
            two.push_back(move(part));
        }
        {
            captured_part part;
            part.name = "b";
            part.data = "2";
            two.push_back(move(part));
        }
        const string two_parts = make_body(two, boundary);
        multipart_limits limits;
        limits.max_parts = 2;
        collect_result got;
        collect_parts(buffered_request(two_parts, boundary), limits, got);
        CHECK(got.success);
        limits.max_parts = 1;
        collect_parts(buffered_request(two_parts, boundary), limits, got);
        CHECK(got.error == std::errc::message_size);
        limits.max_parts = 0;
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.error == std::errc::message_size);
        const string zero_parts = make_body(captured_parts{}, boundary);
        collect_parts(buffered_request(zero_parts, boundary), limits, got);
        CHECK(got.success);
        CHECK(got.parts.empty());
    }
    SECTION("zero part size permits only empty parts") {
        captured_parts empty;
        {
            captured_part part;
            part.name = "e";
            empty.push_back(move(part));
        }
        multipart_limits limits;
        limits.max_part_size = 0;
        collect_result got;
        collect_parts(buffered_request(make_body(empty, boundary), boundary), limits, got);
        CHECK(got.success);
        REQUIRE(got.parts.size() == 1);
        CHECK(got.parts[0].data.empty());
        collect_parts(buffered_request(body, boundary), limits, got);
        CHECK(got.error == std::errc::message_size);
    }
}

TEST_CASE("multipart streaming reader propagates handler, sink and source failures", "[multipart]") {
    const string boundary = "E";
    captured_part part;
    part.name = "a";
    part.data = "abcdef";
    captured_parts parts;
    parts.push_back(part);
    const string body = make_body(parts, boundary);
    SECTION("begin error") {
        std::size_t sink_calls = 0;
        std::size_t ends = 0;
        const auto result = read_multipart(
            buffered_request(body, boundary),
            [](const multipart_part_info &) -> std::error_code { return std::make_error_code(std::errc::permission_denied); },
            [&](string_view) -> std::error_code {
                ++sink_calls;
                return {};
            },
            [&]() -> std::error_code {
                ++ends;
                return {};
            },
            {});
        CHECK(result.error() == std::errc::permission_denied);
        CHECK(sink_calls == 0);
        CHECK(ends == 0);
    }
    SECTION("sink error") {
        std::size_t sink_calls = 0;
        std::size_t ends = 0;
        const auto result = read_multipart(
            streaming_request(body, boundary, 1), [](const multipart_part_info &) -> std::error_code { return {}; },
            [&](string_view) -> std::error_code {
                ++sink_calls;
                return sink_calls == 2 ? std::make_error_code(std::errc::permission_denied) : std::error_code{};
            },
            [&]() -> std::error_code {
                ++ends;
                return {};
            },
            {});
        CHECK(result.error() == std::errc::permission_denied);
        CHECK(sink_calls == 2);
        CHECK(ends == 0);
    }
    SECTION("end error") {
        std::size_t sink_calls = 0;
        std::size_t ends = 0;
        const auto result = read_multipart(
            buffered_request(body, boundary), [](const multipart_part_info &) -> std::error_code { return {}; },
            [&](string_view) -> std::error_code {
                ++sink_calls;
                return {};
            },
            [&]() -> std::error_code {
                ++ends;
                return std::make_error_code(std::errc::permission_denied);
            },
            {});
        CHECK(result.error() == std::errc::permission_denied);
        CHECK(sink_calls > 0);
        CHECK(ends == 1);
    }
    SECTION("handler exceptions become io_error") {
        std::size_t sink_calls = 0;
        const auto begin_thrown = read_multipart(
            buffered_request(body, boundary),
            [](const multipart_part_info &) -> std::error_code { throw std::errc::permission_denied; },
            [&](string_view) -> std::error_code {
                ++sink_calls;
                return {};
            },
            []() -> std::error_code { return {}; }, {});
        CHECK(begin_thrown.error() == std::errc::io_error);
        CHECK(sink_calls == 0);
        const auto sink_thrown = read_multipart(
            buffered_request(body, boundary), [](const multipart_part_info &) -> std::error_code { return {}; },
            [](string_view) -> std::error_code { throw std::errc::permission_denied; }, []() -> std::error_code { return {}; }, {});
        CHECK(sink_thrown.error() == std::errc::io_error);
        const auto end_thrown = read_multipart(
            buffered_request(body, boundary), [](const multipart_part_info &) -> std::error_code { return {}; },
            [](string_view) -> std::error_code { return {}; }, []() -> std::error_code { throw std::errc::permission_denied; }, {});
        CHECK(end_thrown.error() == std::errc::io_error);
    }
    SECTION("source errors propagate unchanged") {
        request incoming;
        request_target target;
        target.path("/");
        incoming = request("POST", move(target));
        incoming.headers({{"Content-Type", content_type_for(boundary)}});
        implements::body_access::attach(
            incoming, [](string &, std::size_t) -> std::error_code { return std::make_error_code(std::errc::permission_denied); });
        const auto result = read_multipart(
            incoming, [](const multipart_part_info &) -> std::error_code { return {}; },
            [](string_view) -> std::error_code { return {}; }, []() -> std::error_code { return {}; }, {});
        CHECK(result.error() == std::errc::permission_denied);
    }
    SECTION("source exceptions become io_error") {
        request incoming;
        request_target target;
        target.path("/");
        incoming = request("POST", move(target));
        incoming.headers({{"Content-Type", content_type_for(boundary)}});
        implements::body_access::attach(incoming,
                                        [](string &, std::size_t) -> std::error_code { throw std::errc::permission_denied; });
        const auto result = read_multipart(
            incoming, [](const multipart_part_info &) -> std::error_code { return {}; },
            [](string_view) -> std::error_code { return {}; }, []() -> std::error_code { return {}; }, {});
        CHECK(result.error() == std::errc::io_error);
    }
}

TEST_CASE("multipart streaming reader consumes streaming bodies once and leaves buffered bodies reusable", "[multipart]") {
    const string boundary = "C";
    captured_part part;
    part.name = "a";
    part.data = "once";
    captured_parts parts;
    parts.push_back(part);
    const string body = make_body(parts, boundary);
    SECTION("streaming request") {
        request incoming = streaming_request(body, boundary, 5);
        collect_result first;
        collect_parts(incoming, multipart_limits{}, first);
        REQUIRE(first.success);
        REQUIRE(first.parts.size() == 1);
        collect_result second;
        collect_parts(incoming, multipart_limits{}, second);
        CHECK_FALSE(second.success);
        CHECK(second.error == std::errc::invalid_argument);
        CHECK(second.parts.empty());
    }
    SECTION("buffered request") {
        request incoming = buffered_request(body, boundary);
        collect_result first;
        collect_parts(incoming, multipart_limits{}, first);
        REQUIRE(first.success);
        collect_result second;
        collect_parts(incoming, multipart_limits{}, second);
        CHECK(second.success);
        REQUIRE(second.parts.size() == 1);
        CHECK(second.parts[0].data == "once");
    }
}

TEST_CASE("multipart streaming reader delivers part data before the request source ends", "[multipart]") {
    bool received = false;
    int step = 0;
    request incoming;
    request_target target;
    target.path("/");
    incoming = request("POST", move(target));
    incoming.headers({{"Content-Type", "multipart/form-data; boundary=\"B\""}});
    implements::body_access::attach(incoming, [&received, step](string &output, std::size_t) mutable -> std::error_code {
        if (step == 0) {
            step = 1;
            output = "--B\r\nContent-Disposition: form-data; name=\"a\"\r\n\r\npayload";
            return {};
        }
        if (step == 1) {
            if (!received) {
                return std::make_error_code(std::errc::operation_not_supported);
            }
            step = 2;
            output = "\r\n--B--\r\n";
            return {};
        }
        return {};
    });
    string data;
    std::size_t calls = 0;
    const auto result = read_multipart(
        incoming, [](const multipart_part_info &) -> std::error_code { return {}; },
        [&](string_view bytes) -> std::error_code {
            received = true;
            ++calls;
            data.append(bytes.data(), bytes.size());
            return {};
        },
        []() -> std::error_code { return {}; }, {});
    CAPTURE(result.error().value());
    REQUIRE(result);
    CHECK(received);
    CHECK(calls == 1);
    CHECK(data == "payload");
}

TEST_CASE("multipart streaming reader keeps chunks bounded for a large generated part", "[multipart]") {
    const string boundary = "StreamingBigPartBoundary";
    const std::size_t size = 2u * 1024u * 1024u + 13u;
    const string prefix = "--StreamingBigPartBoundary\r\nContent-Disposition: form-data; name=\"big\"\r\n\r\n";
    const string suffix = "\r\n--StreamingBigPartBoundary--\r\n";
    int step = 0;
    std::size_t generated = 0;
    request incoming;
    request_target target;
    target.path("/");
    incoming = request("POST", move(target));
    incoming.headers({{"Content-Type", content_type_for(boundary)}});
    implements::body_access::attach(
        incoming, [prefix, suffix, size, generated, step](string &output, std::size_t maximum) mutable -> std::error_code {
            if (step == 0) {
                step = 1;
                output = prefix;
                return {};
            }
            if (step == 1) {
                if (generated >= size) {
                    step = 2;
                    output = suffix;
                    return {};
                }
                std::size_t count = 4096;
                if (count > size - generated) {
                    count = size - generated;
                }
                if (count > maximum) {
                    count = maximum;
                }
                output.resize(count);
                for (std::size_t i = 0; i < count; ++i) {
                    output[i] = pattern_byte(generated + i);
                }
                generated += count;
                return {};
            }
            if (step == 2) {
                return {};
            }
            return {};
        });
    std::size_t received = 0;
    std::size_t max_chunk = 0;
    std::size_t chunks = 0;
    bool bytes_ok = true;
    multipart_limits limits;
    limits.max_part_size = size;
    const auto result = read_multipart(
        incoming, [](const multipart_part_info &) -> std::error_code { return {}; },
        [&](string_view bytes) -> std::error_code {
            ++chunks;
            if (bytes.size() > max_chunk) {
                max_chunk = bytes.size();
            }
            for (std::size_t i = 0; i < bytes.size(); ++i) {
                if (bytes[i] != pattern_byte(received + i)) {
                    bytes_ok = false;
                }
            }
            received += bytes.size();
            return {};
        },
        []() -> std::error_code { return {}; }, limits);
    REQUIRE(result);
    CHECK(bytes_ok);
    CHECK(received == size);
    CHECK(chunks > 1);
    CHECK(max_chunk <= 8192);
}

TEST_CASE("multipart streaming writer matches the buffered encoding and round-trips move-only inputs", "[multipart]") {
    const string boundary = "WriterBoundary";
    const captured_parts expected = writer_expected();
    SECTION("byte-identical to encode_multipart with bounded output") {
        for (const std::size_t maximum: {std::size_t{1}, std::size_t{7}, std::size_t{16384}}) {
            auto inputs = writer_inputs(expected, 3, false);
            body_source source = make_multipart_source(move(inputs), boundary);
            string wire;
            const auto error = drain_source(source, maximum, wire);
            CHECK_FALSE(error);
            CHECK(wire == encode_multipart(buffered_form_parts(expected), boundary));
        }
    }
    SECTION("round trip through a streaming request") {
        auto inputs = writer_inputs(expected, 5, false);
        request outgoing = buffered_request("", boundary);
        implements::body_access::attach(outgoing, make_multipart_source(move(inputs), boundary));
        collect_result got;
        collect_parts(outgoing, multipart_limits{}, got);
        REQUIRE(got.success);
        REQUIRE(got.parts.size() == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CHECK(got.parts[i].name == expected[i].name);
            CHECK(got.parts[i].filename.has_value() == expected[i].filename.has_value());
            if (expected[i].filename) {
                CHECK(*got.parts[i].filename == *expected[i].filename);
            }
            CHECK(got.parts[i].content_type == expected[i].content_type);
            CHECK(got.parts[i].data == expected[i].data);
        }
    }
    SECTION("empty source delegate encodes an empty part") {
        multipart_part_sources inputs;
        multipart_part_source input;
        input.info.name = "empty";
        input.info.filename.emplace("empty.bin");
        input.info.content_type = "application/octet-stream";
        inputs.push_back(move(input));
        body_source source = make_multipart_source(move(inputs), "EmptySourceBoundary");
        string wire;
        CHECK_FALSE(drain_source(source, 16384, wire));
        CHECK(wire == "--EmptySourceBoundary\r\nContent-Disposition: form-data; name=\"empty\"; filename=\"empty.bin\"\r\n"
                      "Content-Type: application/octet-stream\r\n\r\n\r\n--EmptySourceBoundary--\r\n");
        collect_result got;
        collect_parts(buffered_request(wire, "EmptySourceBoundary"), multipart_limits{}, got);
        REQUIRE(got.success);
        REQUIRE(got.parts.size() == 1);
        CHECK(got.parts[0].data.empty());
        CHECK(got.parts[0].filename);
        if (got.parts[0].filename) {
            CHECK(*got.parts[0].filename == "empty.bin");
        }
    }
}

TEST_CASE("multipart streaming writer reports boundary conflicts and invalid input", "[multipart]") {
    const string boundary = "ConflictBoundary";
    SECTION("delimiter fragment in part data") {
        for (const std::size_t chunk: {std::size_t{1}, std::size_t{3}, std::size_t{5}}) {
            multipart_part_sources inputs;
            multipart_part_source input;
            input.info.name = "file";
            input.source = source_from_bytes("prefix\r\n--ConflictBoundarysuffix", chunk);
            inputs.push_back(move(input));
            body_source source = make_multipart_source(move(inputs), boundary);
            string wire;
            const auto error = drain_source(source, 16384, wire);
            CHECK(error == std::errc::invalid_argument);
        }
    }
    SECTION("boundary prefixes in data remain valid") {
        const string plain_boundary = "NoConflict";
        string data = "before";
        data += "--NoConflict";
        data += "\r\n--NoConflic";
        data += "X";
        data += "\r\n--NoConfli";
        data += "c";
        data += "\r\n--NoConfl";
        data += "\r\n";
        multipart_part_sources inputs;
        multipart_part_source input;
        input.info.name = "data";
        input.source = source_from_bytes(data, 2);
        inputs.push_back(move(input));
        body_source source = make_multipart_source(move(inputs), plain_boundary);
        string wire;
        CHECK_FALSE(drain_source(source, 16384, wire));
        collect_result got;
        collect_parts(buffered_request(wire, plain_boundary), multipart_limits{}, got);
        REQUIRE(got.success);
        REQUIRE(got.parts.size() == 1);
        CHECK(got.parts[0].data == data);
    }
    SECTION("no parts") {
        body_source source = make_multipart_source(multipart_part_sources{}, "EmptyBoundary");
        string wire;
        CHECK_FALSE(drain_source(source, 16384, wire));
        CHECK(wire == "--EmptyBoundary--\r\n");
        collect_result got;
        collect_parts(buffered_request(wire, "EmptyBoundary"), multipart_limits{}, got);
        CHECK(got.success);
        CHECK(got.parts.empty());
    }
    SECTION("invalid boundary") {
        vector<string> boundaries;
        boundaries.emplace_back("");
        boundaries.emplace_back("trailing ");
        boundaries.emplace_back(71, 'b');
        boundaries.emplace_back("bad;char");
        boundaries.emplace_back("bad\r\nchar");
        for (const auto &bad: boundaries) {
            body_source source = make_multipart_source(multipart_part_sources{}, bad);
            string wire;
            CHECK(drain_source(source, 16384, wire) == std::errc::invalid_argument);
        }
    }
    SECTION("invalid metadata") {
        const auto expect_invalid = [](const string &name, const string &filename, bool has_filename, const string &type) {
            multipart_part_sources inputs;
            multipart_part_source input;
            input.info.name = name;
            if (has_filename) {
                input.info.filename.emplace(filename);
            }
            input.info.content_type = type;
            inputs.push_back(move(input));
            body_source source = make_multipart_source(move(inputs), "ValidBoundary");
            string wire;
            CHECK(drain_source(source, 16384, wire) == std::errc::invalid_argument);
        };
        expect_invalid("bad\r\nname", "", false, "");
        expect_invalid("ok", "bad\rname", true, "");
        expect_invalid("ok", "bad\nname", true, "");
        expect_invalid("ok", "", false, "text/plain\r\nX: y");
        expect_invalid("ok", "", false, "text/plain\rX");
    }
    SECTION("inner source errors propagate") {
        multipart_part_sources inputs;
        multipart_part_source input;
        input.info.name = "file";
        input.source = [step = 0](string &output, std::size_t) mutable -> std::error_code {
            if (step == 0) {
                step = 1;
                output = "abc";
                return {};
            }
            return std::make_error_code(std::errc::permission_denied);
        };
        inputs.push_back(move(input));
        body_source source = make_multipart_source(move(inputs), "ErrorBoundary");
        string wire;
        CHECK(drain_source(source, 16384, wire) == std::errc::permission_denied);
    }
    SECTION("oversized source blocks are rejected before reaching the wire") {
        multipart_part_sources inputs;
        multipart_part_source part;
        part.info.name = "file";
        part.source = [](string &block, std::size_t maximum) -> std::error_code {
            block.resize(maximum + 1, 'x');
            return {};
        };
        inputs.push_back(move(part));
        auto source = make_multipart_source(move(inputs), "Oversize");
        string output;
        CHECK(source(output, 16384) == std::errc::message_size);
        output.clear();
        CHECK(source(output, 16384) == std::errc::message_size);
        CHECK(output.empty());
    }
    SECTION("zero maximum") {
        multipart_part_sources inputs;
        multipart_part_source input;
        input.info.name = "file";
        inputs.push_back(move(input));
        body_source source = make_multipart_source(move(inputs), "ZeroBoundary");
        string block;
        CHECK(source(block, 0) == std::errc::invalid_argument);
        CHECK(block.empty());
    }
}

TEST_CASE("multipart streaming uploads over HTTP/1.1 chunked and HTTP/2 DATA preserve bytes and hash", "[multipart][network]") {
    static const std::uint64_t expected_hash = payload_hash(large_payload_size);
    bool h2 = false;
    SECTION("HTTP/1.1 chunked") {
        h2 = false;
    }
    SECTION("HTTP/2 DATA") {
        h2 = true;
    }
    server_options config;
    config.protocol = protocol_for(h2);
    config.max_request_body_size = large_payload_size + 64u * 1024u;
    config.request_timeout = std::chrono::seconds{60};
    network_fixture service(config);
    service.server_.post("/upload", [h2](const request &incoming) -> response {
        if (incoming.version() != (h2 ? http_version::http_2 : http_version::http_1_1)) {
            return response{http_code::internal_server_error}.body("protocol");
        }
        if (!incoming.streaming()) {
            return response{http_code::internal_server_error}.body("streaming");
        }
        if (h2) {
            if (!incoming.header("Transfer-Encoding").empty()) {
                return response{http_code::internal_server_error}.body("transfer-encoding");
            }
        } else if (incoming.header("Transfer-Encoding") != "chunked") {
            return response{http_code::internal_server_error}.body("chunked");
        }
        struct upload_state {
            std::size_t begins{0};
            std::size_t ends{0};
            std::size_t chunks{0};
            std::size_t max_chunk{0};
            std::size_t bytes{0};
            std::uint64_t hash{14695981039346656037ULL};
            bool metadata_ok{true};
            bool pattern_ok{true};
        };
        upload_state state;
        multipart_limits limits;
        limits.max_parts = 4;
        limits.max_header_size = 64u * 1024u;
        limits.max_part_size = large_payload_size;
        const auto read = read_multipart(
            incoming,
            [&](const multipart_part_info &info) -> std::error_code {
                ++state.begins;
                state.metadata_ok = state.metadata_ok && info.name == "file" && info.filename && *info.filename == "payload.bin" &&
                                    info.content_type == "application/octet-stream";
                return {};
            },
            [&](string_view bytes) -> std::error_code {
                ++state.chunks;
                if (bytes.size() > state.max_chunk) {
                    state.max_chunk = bytes.size();
                }
                for (std::size_t i = 0; i < bytes.size(); ++i) {
                    state.hash ^= static_cast<unsigned char>(bytes[i]);
                    state.hash *= 1099511628211ULL;
                    if (bytes[i] != pattern_byte(state.bytes + i)) {
                        state.pattern_ok = false;
                    }
                }
                state.bytes += bytes.size();
                return {};
            },
            [&]() -> std::error_code {
                ++state.ends;
                return {};
            },
            limits);
        if (!read) {
            return response{http_code::internal_server_error}.body("read");
        }
        if (state.begins != 1 || state.ends != 1) {
            return response{http_code::internal_server_error}.body("callbacks");
        }
        if (!state.metadata_ok) {
            return response{http_code::internal_server_error}.body("metadata");
        }
        if (state.bytes != large_payload_size) {
            return response{http_code::internal_server_error}.body("bytes");
        }
        if (!state.pattern_ok) {
            return response{http_code::internal_server_error}.body("pattern");
        }
        if (state.hash != expected_hash) {
            return response{http_code::internal_server_error}.body("hash");
        }
        if (state.chunks <= 1) {
            return response{http_code::internal_server_error}.body("chunks");
        }
        if (state.max_chunk > 64u * 1024u) {
            return response{http_code::internal_server_error}.body("chunk-size");
        }
        return response::ok("ok");
    });
    service.start();
    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{60};
    client agent(service.url, options);
    multipart_part_sources inputs;
    multipart_part_source input;
    input.info.name = "file";
    input.info.filename.emplace("payload.bin");
    input.info.content_type = "application/octet-stream";
    input.source = pattern_source(large_payload_size);
    inputs.push_back(move(input));
    request_target target;
    target.path("/upload");
    request outgoing("POST", move(target));
    string type = "multipart/form-data; boundary=\"";
    type += large_boundary;
    type.push_back('"');
    outgoing.headers({{"Content-Type", type}});
    outgoing.source(make_multipart_source(move(inputs), large_boundary));
    const auto reply = agent.send(outgoing);
    CAPTURE(h2, reply.error().value(), reply.error().message());
    REQUIRE(reply);
    CHECK(reply->status() == http_code::ok);
    CHECK(reply->body() == "ok");
}

TEST_CASE("multipart streaming uploads keep the server request body limit authoritative", "[multipart][network]") {
    bool h2 = false;
    SECTION("HTTP/1.1 chunked") {
        h2 = false;
    }
    SECTION("HTTP/2 DATA") {
        h2 = true;
    }
    rainy::core::concurrency::atomic<bool> saw_limit{false};
    server_options config;
    config.protocol = protocol_for(h2);
    config.max_request_body_size = 128;
    config.request_timeout = std::chrono::seconds{10};
    network_fixture service(config);
    service.server_.post("/limited", [&](const request &incoming) -> response {
        const auto read = read_multipart(
            incoming, [](const multipart_part_info &) -> std::error_code { return {}; },
            [](string_view) -> std::error_code { return {}; }, []() -> std::error_code { return {}; }, multipart_limits{});
        if (read.error() == std::errc::message_size) {
            saw_limit.store(true);
        }
        return response{http_code::bad_request};
    });
    service.start();
    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);
    captured_part part;
    part.name = "a";
    part.data = string(200, 'x');
    captured_parts parts;
    parts.push_back(part);
    const string body = make_body(parts, "Lim");
    request_target target;
    target.path("/limited");
    request outgoing("POST", move(target));
    outgoing.headers({{"Content-Type", "multipart/form-data; boundary=\"Lim\""}});
    outgoing.source([data = body, offset = std::size_t{0}](string &output, std::size_t maximum) mutable -> std::error_code {
        if (offset >= data.size()) {
            return {};
        }
        std::size_t count = data.size() - offset;
        if (count > maximum) {
            count = maximum;
        }
        output.append(data.data() + offset, count);
        offset += count;
        return {};
    });
    const auto reply = agent.send(outgoing);
    CAPTURE(h2, reply.error().value(), reply.error().message());
    REQUIRE(reply);
    CHECK(reply->status() == http_code::payload_too_large);
    CHECK(saw_limit.load());
}
