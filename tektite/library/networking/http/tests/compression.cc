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
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/compression.hpp>
#include <rainy/networking/http/server.hpp>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;

    class compression_fixture {
    public:
        explicit compression_fixture(server_options options) : server_(rainy::utility::move(options)) {
        }

        ~compression_fixture() {
            stop();
        }

        rain_fn start() -> void {
            REQUIRE_FALSE(server_.bind({"127.0.0.1", 0}));
            const auto port = server_.local_address().port;
            REQUIRE(port != 0);
            char digits[5];
            const auto text = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            url = "http://127.0.0.1:";
            url.append(digits, static_cast<std::size_t>(text.ptr - digits));
            worker_.start([this] { error = server_.serve(); });
        }

        rain_fn stop() -> void {
            server_.stop();
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        server server_;
        string url;
        std::error_code error;

    private:
        rainy::foundation::concurrency::thread worker_;
    };

    rain_fn protocol_for(const bool h2) -> protocol_policy {
        return h2 ? protocol_policy::http_2_only : protocol_policy::http_1_1_only;
    }

    rain_fn request_for(const string_view method, const string_view path, const http_version version = http_version::http_1_1)
        -> request {
        request_target target;
        target.path(path);
        return request(method, rainy::utility::move(target), version);
    }

    rain_fn repeated(std::size_t remaining, const char value = 'x') -> body_source {
        return [remaining, value](string &output, const std::size_t maximum) mutable -> std::error_code {
            const auto block = maximum < 4096 ? maximum : 4096;
            const auto count = remaining < block ? remaining : block;
            output.resize(count, value);
            remaining -= count;
            return {};
        };
    }

    rain_fn lower_equals(const string &text, const string_view wanted) -> bool {
        if (text.size() != wanted.size()) {
            return false;
        }
        for (std::size_t index = 0; index < text.size(); ++index) {
            char left = text[index];
            char right = wanted[index];
            if (left >= 'A' && left <= 'Z') {
                left = static_cast<char>(left + ('a' - 'A'));
            }
            if (right >= 'A' && right <= 'Z') {
                right = static_cast<char>(right + ('a' - 'A'));
            }
            if (left != right) {
                return false;
            }
        }
        return true;
    }

    rain_fn header_count(const response &reply, const string_view name) -> std::size_t {
        std::size_t count = 0;
        for (const auto &field: reply.headers()) {
            if (lower_equals(field.name, name)) {
                ++count;
            }
        }
        return count;
    }

    rain_fn header_first(const response &reply, const string_view name) -> string {
        for (const auto &field: reply.headers()) {
            if (lower_equals(field.name, name)) {
                return field.value;
            }
        }
        return {};
    }

    rain_fn vary_token_count(const response &reply, const string_view token) -> std::size_t {
        std::size_t count = 0;
        for (const auto &field: reply.headers()) {
            if (!lower_equals(field.name, "vary")) {
                continue;
            }
            const auto value = field.value.to_lower_copy();
            for (std::size_t offset = 0;;) {
                const auto found = value.find(token, offset);
                if (found == string::npos) {
                    break;
                }
                ++count;
                offset = found + token.size();
            }
        }
        return count;
    }

    rain_fn vary_has_token(const response &reply, const string_view token) -> bool {
        return vary_token_count(reply, token) != 0;
    }

    rain_fn parse_size(const string_view text, std::size_t &value) -> bool {
        const auto parsed = rainy::core::text::from_chars(text.data(), text.data() + text.size(), value);
        return parsed && parsed.ptr == text.data() + text.size();
    }

    rain_fn decimal_size(const std::size_t value) -> string {
        char digits[32];
        const auto text = rainy::core::text::to_chars(digits, digits + sizeof(digits), value);
        return string(digits, static_cast<std::size_t>(text.ptr - digits));
    }

#if RAINY_HAS_COMPRESSION
    rain_fn encode_gzip(const string_view input, string &output) -> std::error_code {
        return implements::compress_gzip(input, output);
    }

    rain_fn decode_gzip(const string_view input, string &output, const std::size_t limit = 0) -> std::error_code {
        implements::inflate_stream inflater{implements::gzip_window_bits};
        if (inflater.error()) {
            return inflater.error();
        }
        output.clear();
        body_sink collect = [&output](const string_view bytes) -> std::error_code {
            output.append(bytes.data(), bytes.size());
            return {};
        };
        std::size_t total = 0;
        if (const auto error = inflater.write(input, collect, limit, total)) {
            return error;
        }
        return inflater.finish(collect, limit, total);
    }
#endif
}

TEST_CASE("HTTP compression options default to disabled", "[compression]") {
    client_options client_config;
    CHECK_FALSE(client_config.auto_decompress);
    CHECK(client_config.max_decoded_body_size == 16u * 1024u * 1024u);

    server_options server_config;
    CHECK_FALSE(server_config.enable_compression);
    CHECK(server_config.compression_min_size == 1024u);

#if RAINY_HAS_COMPRESSION
    CHECK(RAINY_HAS_COMPRESSION == 1);
#else
    CHECK(RAINY_HAS_COMPRESSION == 0);
#endif
}

TEST_CASE("HTTP disabled compression preserves strong validators and response headers", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    server_options config;
    config.protocol = protocol_for(h2);
    compression_fixture service(config);
    const string payload(2048, 'd');
    service.server_.get("/tag", [payload](const request &) {
        return response{}.header("ETag", "\"original\"").header("Vary", "Origin").body(payload);
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);
    const auto reply = agent.get("/tag", {{"Accept-Encoding", "gzip, identity;q=0"}});
    REQUIRE(reply);
    CHECK(reply->status() == http_code::ok);
    CHECK(reply->body() == payload);
    CHECK(header_first(*reply, "ETag") == "\"original\"");
    CHECK(header_count(*reply, "Content-Encoding") == 0);
    CHECK(header_count(*reply, "Vary") == 1);
    CHECK(header_first(*reply, "Vary") == "Origin");

    service.stop();
    CHECK_FALSE(service.error);
}

#if !RAINY_HAS_COMPRESSION
TEST_CASE("HTTP compression opt-in reports unsupported when built without zlib", "[compression]") {
    server_options server_config;
    server_config.enable_compression = true;
    server service(server_config);
    CHECK(service.bind({"127.0.0.1", 0}) == std::errc::protocol_not_supported);
    CHECK(service.local_address().port == 0);

    client_options client_config;
    client_config.auto_decompress = true;
    client agent("http://127.0.0.1:1", client_config);
    CHECK(agent.get("/").error() == std::errc::protocol_not_supported);
}
#endif

#if RAINY_HAS_COMPRESSION
TEST_CASE("HTTP gzip buffered bodies round trip on HTTP/1.1 and HTTP/2", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    string binary;
    for (int value = 0; value != 256; ++value) {
        binary.push_back(static_cast<char>(value));
    }
    binary.push_back('\0');
    binary += "binary";

    string unicode = "\xE9\x9B\xA8\xE7\x9F\xA5\xE7\x9A\x84\xE5\xB0\x8F\xE5\xB1\x8B";
    unicode += " \xF0\x9F\x8C\xA7 HTTP gzip";

    string large;
    large.resize(64u * 1024u);
    for (std::size_t index = 0; index < large.size(); ++index) {
        large[index] = static_cast<char>(index % 251);
    }

    struct payload_case {
        const char *path;
        string payload;
    };
    payload_case payloads[] = {
        {"/empty", string{}},
        {"/binary", binary},
        {"/unicode", unicode},
        {"/large", large},
    };

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    config.compression_min_size = 0;
    compression_fixture service(config);
    for (const auto &item: payloads) {
        service.server_.get(item.path, [payload = item.payload](const request &) {
            return response{}.content_type("application/octet-stream").body({payload.data(), payload.size()});
        });
    }
    service.start();

    client_options raw_config;
    raw_config.protocol = config.protocol;
    raw_config.timeout = std::chrono::seconds{10};
    client raw_agent(service.url, raw_config);

    client_options decoded_config = raw_config;
    decoded_config.auto_decompress = true;
    client decoded_agent(service.url, decoded_config);

    for (const auto &item: payloads) {
        CAPTURE(h2, item.path, item.payload.size());
        const auto raw = raw_agent.get(item.path, {{"Accept-Encoding", "gzip"}});
        REQUIRE(raw);
        CHECK(raw->status() == http_code::ok);
        CHECK(header_first(*raw, "Content-Encoding") == "gzip");
        CHECK(vary_has_token(*raw, "accept-encoding"));
        string unpacked;
        REQUIRE_FALSE(decode_gzip({raw->body().data(), raw->body().size()}, unpacked));
        CHECK(unpacked == item.payload);
        if (!h2) {
            CHECK(header_first(*raw, "Content-Length") == decimal_size(raw->body().size()));
        }

        const auto decoded = decoded_agent.get(item.path);
        CAPTURE(decoded.error().value(), decoded.error().message());
        REQUIRE(decoded);
        CHECK(decoded->status() == http_code::ok);
        CHECK(decoded->body() == item.payload);
        CHECK(header_count(*decoded, "Content-Encoding") == 0);
        CHECK(header_count(*decoded, "Content-Length") == 0);
        CHECK(decoded->body().size() == item.payload.size());
    }

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP gzip streams a source larger than sixteen mebibytes", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    constexpr std::size_t byte_count = 16u * 1024u * 1024u + 1u;
    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/large", [byte_count](const request &) { return response{}.source(repeated(byte_count, 'x')); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{30};
    options.auto_decompress = true;
    options.max_decoded_body_size = 0;
    client agent(service.url, options);

    std::size_t received = 0;
    std::size_t notifications = 0;
    bool content_matches = true;
    const auto reply = agent.send(request_for("GET", "/large"), [&](const string_view bytes) -> std::error_code {
        for (const char value: bytes) {
            content_matches = content_matches && value == 'x';
        }
        received += bytes.size();
        ++notifications;
        return {};
    });
    CAPTURE(h2, reply.error().value(), reply.error().message(), received, notifications);
    REQUIRE(reply);
    CHECK(reply->status() == http_code::ok);
    CHECK(reply->body().empty());
    CHECK(received == byte_count);
    CHECK(notifications > 1);
    CHECK(content_matches);
    CHECK(header_count(*reply, "Content-Encoding") == 0);
    CHECK(header_count(*reply, "Content-Length") == 0);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP compressed streams advance before the source is finished", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    struct incremental_state {
        rainy::foundation::concurrency::mutex mutex;
        rainy::foundation::concurrency::condition_variable changed;
        bool released{false};
        bool continued{false};
        unsigned phase{0};
    };
    const auto state = rainy::core::memory::make_shared<incremental_state>();

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/incremental", [state](const request &) {
        return response{}.source([state](string &output, const std::size_t maximum) -> std::error_code {
            if (state->phase == 0) {
                state->phase = 1;
                const auto count = maximum < 4096 ? maximum : static_cast<std::size_t>(4096);
                output.resize(count, 'a');
                return {};
            }
            if (state->phase == 1) {
                rainy::foundation::concurrency::unique_lock lock(state->mutex);
                if (!state->changed.wait_for(lock, std::chrono::seconds{3}, [state] { return state->released; })) {
                    return std::make_error_code(std::errc::timed_out);
                }
                state->continued = true;
                state->phase = 2;
                const auto count = maximum < 4096 ? maximum : static_cast<std::size_t>(4096);
                output.resize(count, 'b');
                return {};
            }
            return {};
        });
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    options.auto_decompress = true;
    options.max_decoded_body_size = 0;
    client agent(service.url, options);

    string received;
    const auto reply = agent.send(request_for("GET", "/incremental"), [&](const string_view bytes) -> std::error_code {
        received.append(bytes.data(), bytes.size());
        rainy::foundation::concurrency::unique_lock lock(state->mutex);
        if (!state->released) {
            state->released = true;
            state->changed.notify_all();
        }
        return {};
    });
    CAPTURE(h2, reply.error().value(), reply.error().message(), received.size());
    REQUIRE(reply);
    string expected(4096, 'a');
    expected += string(4096, 'b');
    CHECK(received == expected);
    {
        rainy::foundation::concurrency::unique_lock lock(state->mutex);
        CHECK(state->continued);
    }
    CHECK(header_count(*reply, "Content-Encoding") == 0);
    CHECK(header_count(*reply, "Content-Length") == 0);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP server content coding negotiation honors quality values and wildcards", "[compression]") {
    server_options config;
    config.protocol = protocol_policy::http_1_1_only;
    config.enable_compression = true;
    config.compression_min_size = 0;
    compression_fixture service(config);
    const string payload(512, 'n');
    service.server_.get("/payload", [payload](const request &) { return response{}.body(payload); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);

    struct negotiation_case {
        const char *header;
        bool gzip;
        unsigned status;
    };
    negotiation_case cases[] = {
        {nullptr, false, 200},
        {"gzip", true, 200},
        {"GZip", true, 200},
        {"x-gzip", true, 200},
        {"gzip;q=0", false, 200},
        {"gzip;q=0.", false, 200},
        {"gzip;q=0.000", false, 200},
        {"gzip;q=0.5", true, 200},
        {"gzip;q=1.", true, 200},
        {"gzip;q=1.0", true, 200},
        {"gzip;q=1.00", true, 200},
        {"gzip;q=1.000", true, 200},
        {"gzip;q=1., identity;q=0", true, 200},
        {"gzip; q=1.", true, 200},
        {"gzip;q=0.5, identity;q=0.8", false, 200},
        {"gzip;q=0.8, identity;q=0.5", true, 200},
        {"gzip;q=0.5, identity;q=0", true, 200},
        {"gzip, identity;q=0", true, 200},
        {"*", true, 200},
        {"*;q=0", false, 406},
        {"gzip;q=0, *;q=1", false, 200},
        {"identity;q=0", false, 406},
        {"gzip;q=0, identity;q=0", false, 406},
        {"br", false, 200},
        {"br, *;q=0", false, 406},
        {"gzip;q=abc", false, 200},
        {"gzip;q=.5", false, 200},
        {"gzip;q=0.0000", false, 200},
        {"gzip;q=1.001", false, 200},
        {"gzip;q=1.5", false, 200},
        {"gzip;q=0.5;level=9", true, 200},
    };
    for (const auto &item: cases) {
        CAPTURE(item.header ? item.header : "<missing>", item.gzip, item.status);
        header_fields headers;
        if (item.header != nullptr) {
            headers.push_back({"Accept-Encoding", item.header});
        }
        const auto reply = agent.get("/payload", headers);
        CAPTURE(reply.error().value(), reply.error().message());
        REQUIRE(reply);
        CHECK(static_cast<unsigned>(reply->status()) == item.status);
        if (item.status == 406) {
            CHECK(reply->body().empty());
            CHECK(header_count(*reply, "Content-Encoding") == 0);
            CHECK(header_count(*reply, "Vary") == 0);
            continue;
        }
        CHECK(vary_has_token(*reply, "accept-encoding"));
        if (item.gzip) {
            CHECK(header_first(*reply, "Content-Encoding") == "gzip");
            string unpacked;
            REQUIRE_FALSE(decode_gzip({reply->body().data(), reply->body().size()}, unpacked));
            CHECK(unpacked == payload);
        } else {
            CHECK(header_count(*reply, "Content-Encoding") == 0);
            CHECK(reply->body() == payload);
        }
    }

    header_fields combined;
    combined.push_back({"Accept-Encoding", "br"});
    combined.push_back({"Accept-Encoding", "gzip"});
    const auto duplicate = agent.get("/payload", combined);
    REQUIRE(duplicate);
    CHECK(header_first(*duplicate, "Content-Encoding") == "gzip");

    header_fields blocked;
    blocked.push_back({"Accept-Encoding", "gzip;q=0"});
    blocked.push_back({"Accept-Encoding", "identity;q=0"});
    const auto unacceptable = agent.get("/payload", blocked);
    REQUIRE(unacceptable);
    CHECK(unacceptable->status() == http_code::not_acceptable);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP gzip thresholds and excluded responses preserve their semantics", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    const string below_threshold(64, 's');
    const string boundary(1024, 'b');
    const string large(2048, 'v');
    const string already(2048, 'z');
    string already_gzip;
    REQUIRE_FALSE(encode_gzip({already.data(), already.size()}, already_gzip));

    rainy::core::concurrency::atomic<unsigned> head_source_calls{0};

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/small", [below_threshold](const request &) { return response{}.body(below_threshold); });
    service.server_.get("/boundary", [boundary](const request &) { return response{}.body(boundary); });
    service.server_.get("/stream-short", [](const request &) { return response{}.source(repeated(8, 'q')); });
    service.server_.get("/sse", [large](const request &) {
        return response{}.header("Content-Type", "text/event-stream; charset=utf-8").body(large);
    });
    service.server_.get("/partial", [large](const request &) { return response{http_code::partial_content}.body(large); });
    service.server_.get("/content-range",
                        [large](const request &) { return response{}.header("Content-Range", "bytes 0-1/2").body(large); });
    service.server_.get("/already-gzip", [already_gzip](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({already_gzip.data(), already_gzip.size()});
    });
    service.server_.get("/no-content", [large](const request &) { return response{http_code::no_content}.body(large); });
    service.server_.get("/not-modified", [large](const request &) { return response{http_code::not_modified}.body(large); });
    service.server_.get("/head-buffered", [large](const request &) { return response{}.body(large); });
    service.server_.get("/head-streaming", [&head_source_calls](const request &) {
        return response{}.source([&head_source_calls](string &output, const std::size_t maximum) -> std::error_code {
            head_source_calls.fetch_add(1);
            const auto count = maximum < 8 ? maximum : static_cast<std::size_t>(8);
            output.resize(count, 'h');
            return {};
        });
    });
    service.server_.get("/vary-origin", [large](const request &) { return response{}.header("Vary", "Origin").body(large); });
    service.server_.get("/vary-existing", [large](const request &) {
        return response{}.header("Vary", "Accept-Encoding").header("Vary", "Origin").body(large);
    });
    service.server_.get("/vary-star", [large](const request &) { return response{}.header("Vary", "*").body(large); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);
    const header_fields gzip_header{{"Accept-Encoding", "gzip"}};

    auto small = agent.get("/small", gzip_header);
    REQUIRE(small);
    CHECK(header_count(*small, "Content-Encoding") == 0);
    CHECK(small->body() == below_threshold);
    CHECK(vary_has_token(*small, "accept-encoding"));

    auto boundary_reply = agent.get("/boundary", gzip_header);
    REQUIRE(boundary_reply);
    CHECK(header_first(*boundary_reply, "Content-Encoding") == "gzip");
    string boundary_plain;
    REQUIRE_FALSE(decode_gzip({boundary_reply->body().data(), boundary_reply->body().size()}, boundary_plain));
    CHECK(boundary_plain == boundary);

    auto short_stream = agent.get("/stream-short", gzip_header);
    REQUIRE(short_stream);
    CHECK(header_first(*short_stream, "Content-Encoding") == "gzip");
    string short_plain;
    REQUIRE_FALSE(decode_gzip({short_stream->body().data(), short_stream->body().size()}, short_plain));
    CHECK(short_plain == string(8, 'q'));

    auto sse = agent.get("/sse", gzip_header);
    REQUIRE(sse);
    CHECK(header_count(*sse, "Content-Encoding") == 0);
    CHECK(sse->body() == large);
    CHECK(vary_token_count(*sse, "accept-encoding") == 1);

    auto partial = agent.get("/partial", gzip_header);
    REQUIRE(partial);
    CHECK(partial->status() == http_code::partial_content);
    CHECK(header_count(*partial, "Content-Encoding") == 0);
    CHECK(partial->body() == large);
    CHECK(vary_token_count(*partial, "accept-encoding") == 1);

    auto range = agent.get("/content-range", gzip_header);
    REQUIRE(range);
    CHECK(header_count(*range, "Content-Encoding") == 0);
    CHECK(range->body() == large);
    CHECK(vary_token_count(*range, "accept-encoding") == 1);

    auto existing = agent.get("/already-gzip", gzip_header);
    REQUIRE(existing);
    CHECK(header_first(*existing, "Content-Encoding") == "gzip");
    CHECK(existing->body() == already_gzip);
    CHECK(vary_token_count(*existing, "accept-encoding") == 1);

    auto no_content = agent.get("/no-content", gzip_header);
    REQUIRE(no_content);
    CHECK(no_content->status() == http_code::no_content);
    CHECK(no_content->body().empty());
    CHECK(header_count(*no_content, "Content-Encoding") == 0);
    CHECK(header_count(*no_content, "Vary") == 0);

    auto not_modified = agent.get("/not-modified", gzip_header);
    REQUIRE(not_modified);
    CHECK(not_modified->status() == http_code::not_modified);
    CHECK(not_modified->body().empty());
    CHECK(header_count(*not_modified, "Content-Encoding") == 0);
    CHECK(vary_token_count(*not_modified, "accept-encoding") == 1);
    CHECK(vary_token_count(*not_modified, "origin") == 0);

    auto head = agent.head("/head-buffered", gzip_header);
    REQUIRE(head);
    CHECK(head->status() == http_code::ok);
    CHECK(head->body().empty());
    CHECK(header_first(*head, "Content-Encoding") == "gzip");
    CHECK(vary_has_token(*head, "accept-encoding"));
    std::size_t compressed_length = 0;
    REQUIRE(parse_size(header_first(*head, "Content-Length"), compressed_length));
    auto head_get = agent.get("/head-buffered", gzip_header);
    REQUIRE(head_get);
    CHECK(compressed_length == head_get->body().size());

    auto streaming_head = agent.head("/head-streaming", gzip_header);
    REQUIRE(streaming_head);
    CHECK(streaming_head->body().empty());
    CHECK(header_first(*streaming_head, "Content-Encoding") == "gzip");
    CHECK(vary_has_token(*streaming_head, "accept-encoding"));
    CHECK(head_source_calls.load() == 0);

    auto vary_origin = agent.get("/vary-origin", gzip_header);
    REQUIRE(vary_origin);
    CHECK(header_first(*vary_origin, "Content-Encoding") == "gzip");
    CHECK(vary_token_count(*vary_origin, "accept-encoding") == 1);
    CHECK(vary_token_count(*vary_origin, "origin") == 1);

    auto vary_existing = agent.get("/vary-existing", gzip_header);
    REQUIRE(vary_existing);
    CHECK(header_first(*vary_existing, "Content-Encoding") == "gzip");
    CHECK(vary_token_count(*vary_existing, "accept-encoding") == 1);
    CHECK(vary_token_count(*vary_existing, "origin") == 1);

    auto vary_star = agent.get("/vary-star", gzip_header);
    REQUIRE(vary_star);
    CHECK(header_first(*vary_star, "Content-Encoding") == "gzip");
    CHECK(header_first(*vary_star, "Vary") == "*");

    client_options decoded_config = options;
    decoded_config.auto_decompress = true;
    client decoded(service.url, decoded_config);
    auto decoded_existing = decoded.get("/already-gzip");
    REQUIRE(decoded_existing);
    CHECK(decoded_existing->body() == already);
    CHECK(header_count(*decoded_existing, "Content-Encoding") == 0);
    CHECK(header_count(*decoded_existing, "Content-Length") == 0);

    auto decoded_head = decoded.head("/head-buffered");
    REQUIRE(decoded_head);
    CHECK(decoded_head->body().empty());
    CHECK(header_first(*decoded_head, "Content-Encoding") == "gzip");
    CHECK(header_count(*decoded_head, "Content-Length") == 1);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP client auto decompression manages negotiation, limits, redirects, and errors", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    const string final_body(2048, 'f');
    const string redirect_body(2048, 'r');
    const string br_body(2048, 'b');
    const string stream_body(2048, 'p');
    string stream_gzip;
    REQUIRE_FALSE(encode_gzip({stream_body.data(), stream_body.size()}, stream_gzip));

    const string limit_body(1000, 'l');
    string limit_gzip;
    REQUIRE_FALSE(encode_gzip({limit_body.data(), limit_body.size()}, limit_gzip));

    const string bomb_body(4u * 1024u * 1024u, '0');
    string bomb_gzip;
    REQUIRE_FALSE(encode_gzip({bomb_body.data(), bomb_body.size()}, bomb_gzip));

    const string truncated_body(2048, 't');
    string truncated_gzip;
    REQUIRE_FALSE(encode_gzip({truncated_body.data(), truncated_body.size()}, truncated_gzip));
    truncated_gzip.resize(truncated_gzip.size() - 8);

    const string crc_body(2048, 'c');
    string crc_gzip;
    REQUIRE_FALSE(encode_gzip({crc_body.data(), crc_body.size()}, crc_gzip));
    crc_gzip[crc_gzip.size() - 8] = static_cast<char>(crc_gzip[crc_gzip.size() - 8] ^ 0x5a);

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/echo-ae", [](const request &incoming) { return response{}.body(incoming.header("Accept-Encoding")); });
    service.server_.get("/final", [final_body](const request &) { return response{}.body(final_body); });
    service.server_.get("/redirect", [redirect_body](const request &) {
        return response{http_code::temporary_redirect}.header("Location", "/final").body(redirect_body);
    });
    service.server_.get("/br", [br_body](const request &) { return response{}.header("Content-Encoding", "br").body(br_body); });
    service.server_.get("/precompressed-stream", [stream_gzip](const request &) {
        const auto offset = rainy::core::memory::make_shared<std::size_t>(0);
        return response{}
            .header("Content-Encoding", "gzip")
            .source([stream_gzip, offset](string &output, const std::size_t maximum) -> std::error_code {
                if (*offset >= stream_gzip.size()) {
                    return {};
                }
                const auto remaining = stream_gzip.size() - *offset;
                const auto count = remaining < maximum ? remaining : maximum;
                output.resize(count);
                for (std::size_t index = 0; index < count; ++index) {
                    output[index] = stream_gzip[*offset + index];
                }
                *offset += count;
                return {};
            });
    });
    service.server_.get("/limit-ok", [limit_gzip](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({limit_gzip.data(), limit_gzip.size()});
    });
    service.server_.get("/bomb", [bomb_gzip](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({bomb_gzip.data(), bomb_gzip.size()});
    });
    service.server_.get("/truncated", [truncated_gzip](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({truncated_gzip.data(), truncated_gzip.size()});
    });
    service.server_.get("/crc", [crc_gzip](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({crc_gzip.data(), crc_gzip.size()});
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{20};
    options.redirects = redirect_policy::always;
    options.auto_decompress = true;
    client agent(service.url, options);

    auto automatic = agent.get("/echo-ae");
    REQUIRE(automatic);
    CHECK(automatic->body() == "gzip");

    auto explicit_identity = agent.get("/echo-ae", {{"Accept-Encoding", "identity"}});
    REQUIRE(explicit_identity);
    CHECK(explicit_identity->body() == "identity");

    auto explicit_block = agent.get("/echo-ae", {{"Accept-Encoding", "gzip;q=0"}});
    REQUIRE(explicit_block);
    CHECK(explicit_block->body() == "gzip;q=0");

    auto explicit_br = agent.get("/echo-ae", {{"Accept-Encoding", "br"}});
    REQUIRE(explicit_br);
    CHECK(explicit_br->body() == "br");

    auto redirected = agent.get("/redirect");
    CAPTURE(redirected.error().value(), redirected.error().message());
    REQUIRE(redirected);
    CHECK(redirected->body() == final_body);

    auto unacceptable_br = agent.get("/br");
    REQUIRE(unacceptable_br);
    CHECK(unacceptable_br->status() == http_code::not_acceptable);
    CHECK(header_count(*unacceptable_br, "Content-Encoding") == 0);

    auto not_gzip = agent.get("/br", {{"Accept-Encoding", "br"}});
    REQUIRE(not_gzip);
    CHECK(not_gzip->body() == br_body);
    CHECK(header_first(*not_gzip, "Content-Encoding") == "br");

    auto streamed = agent.get("/precompressed-stream");
    REQUIRE(streamed);
    CHECK(streamed->body() == stream_body);
    CHECK(header_count(*streamed, "Content-Encoding") == 0);
    CHECK(header_count(*streamed, "Content-Length") == 0);

    client_options raw_config = options;
    raw_config.auto_decompress = false;
    client raw_agent(service.url, raw_config);
    auto raw = raw_agent.get("/limit-ok", {{"Accept-Encoding", "gzip"}});
    REQUIRE(raw);
    CHECK(raw->body() == limit_gzip);
    CHECK(header_first(*raw, "Content-Encoding") == "gzip");

    client_options exact_config = options;
    exact_config.max_decoded_body_size = limit_body.size();
    client exact_agent(service.url, exact_config);
    auto exact = exact_agent.get("/limit-ok");
    REQUIRE(exact);
    CHECK(exact->body() == limit_body);

    client_options low_config = options;
    low_config.max_decoded_body_size = limit_body.size() - 1;
    client low_agent(service.url, low_config);
    CHECK(low_agent.get("/limit-ok").error() == std::errc::message_size);
    auto recovered = low_agent.get("/echo-ae");
    REQUIRE(recovered);
    CHECK(recovered->body() == "gzip");

    client_options wire_config = options;
    wire_config.max_response_body_size = limit_gzip.size() - 1;
    wire_config.max_decoded_body_size = 0;
    client wire_agent(service.url, wire_config);
    CHECK(wire_agent.get("/limit-ok").error() == std::errc::message_size);

    client_options bomb_config = options;
    bomb_config.max_decoded_body_size = 4096;
    client bomb_agent(service.url, bomb_config);
    CHECK(bomb_agent.get("/bomb").error() == std::errc::message_size);
    auto after_bomb = bomb_agent.get("/echo-ae");
    REQUIRE(after_bomb);
    CHECK(after_bomb->body() == "gzip");

    CHECK(agent.get("/truncated").error() == std::errc::illegal_byte_sequence);
    auto after_truncated = agent.get("/echo-ae");
    REQUIRE(after_truncated);
    CHECK(after_truncated->body() == "gzip");

    CHECK(agent.get("/crc").error() == std::errc::illegal_byte_sequence);
    auto after_crc = agent.get("/echo-ae");
    REQUIRE(after_crc);
    CHECK(after_crc->body() == "gzip");

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP decompression propagates sink failures and keeps serving requests", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/long", [](const request &) { return response{}.source(repeated(512u * 1024u, 'z')); });
    service.server_.get("/ok", [](const request &) { return response{}.body("ok"); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{15};
    options.auto_decompress = true;
    options.max_decoded_body_size = 0;
    client agent(service.url, options);

    std::size_t notifications = 0;
    const auto interrupted = agent.send(request_for("GET", "/long"), [&](const string_view) -> std::error_code {
        ++notifications;
        return std::make_error_code(std::errc::permission_denied);
    });
    CAPTURE(h2, interrupted.error().value(), interrupted.error().message());
    CHECK(interrupted.error() == std::errc::permission_denied);
    CHECK(notifications == 1);

    auto recovered = agent.get("/ok");
    REQUIRE(recovered);
    CHECK(recovered->body() == "ok");

    const auto thrown =
        agent.send(request_for("GET", "/long"), [](const string_view) -> std::error_code { throw std::errc::permission_denied; });
    CHECK(thrown.error() == std::errc::io_error);
    auto recovered_after_throw = agent.get("/ok");
    REQUIRE(recovered_after_throw);
    CHECK(recovered_after_throw->body() == "ok");

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP client auto decompression preserves encoded partial responses", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    const string representation(2048, 'r');
    string encoded;
    REQUIRE_FALSE(encode_gzip({representation.data(), representation.size()}, encoded));
    REQUIRE(encoded.size() > 10);
    const string prefix(encoded.data(), 10);
    string partial_range("bytes 0-9/");
    partial_range += decimal_size(encoded.size());
    string full_range("bytes 0-");
    full_range += decimal_size(encoded.size() - 1);
    full_range += "/";
    full_range += decimal_size(encoded.size());

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/partial", [prefix, partial_range](const request &) {
        return response{http_code::partial_content}
            .header("Content-Range", {partial_range.data(), partial_range.size()})
            .header("Content-Encoding", "gzip")
            .body({prefix.data(), prefix.size()});
    });
    service.server_.get("/content-range", [encoded, full_range](const request &) {
        return response{}
            .header("Content-Range", {full_range.data(), full_range.size()})
            .header("Content-Encoding", "gzip")
            .body({encoded.data(), encoded.size()});
    });
    service.server_.get("/full", [encoded](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({encoded.data(), encoded.size()});
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    options.auto_decompress = true;
    options.max_decoded_body_size = 0;
    client agent(service.url, options);

    const auto partial = agent.get("/partial");
    CAPTURE(h2, partial.error().value(), partial.error().message());
    REQUIRE(partial);
    CHECK(partial->status() == http_code::partial_content);
    CHECK(partial->body() == prefix);
    CHECK(header_first(*partial, "Content-Encoding") == "gzip");
    CHECK(header_first(*partial, "Content-Range") == partial_range);
    if (!h2) {
        CHECK(header_first(*partial, "Content-Length") == decimal_size(prefix.size()));
    }

    const auto content_range = agent.get("/content-range");
    CAPTURE(h2, content_range.error().value(), content_range.error().message());
    REQUIRE(content_range);
    CHECK(content_range->status() == http_code::ok);
    CHECK(content_range->body() == encoded);
    CHECK(header_first(*content_range, "Content-Encoding") == "gzip");
    CHECK(header_first(*content_range, "Content-Range") == full_range);

    const auto full = agent.get("/full");
    CAPTURE(h2, full.error().value(), full.error().message());
    REQUIRE(full);
    CHECK(full->status() == http_code::ok);
    CHECK(full->body() == representation);
    CHECK(header_count(*full, "Content-Encoding") == 0);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP gzip sources enforce the raw response byte limit", "[compression]") {
    constexpr std::size_t limit = 4096;
    const string payload(limit, 'x');
    string chunk;
    string wire;
    string over_wire;
    std::error_code error;

    auto exact = implements::make_gzip_source(repeated(limit, 'x'), limit);
    for (;;) {
        error = exact(chunk, 7);
        if (error || chunk.empty()) {
            break;
        }
        wire.append(chunk.data(), chunk.size());
    }
    REQUIRE_FALSE(error);
    CHECK(wire.size() < limit);
    string decoded;
    REQUIRE_FALSE(decode_gzip(wire, decoded));
    CHECK(decoded == payload);

    auto over = implements::make_gzip_source(repeated(limit + 1, 'x'), limit);
    bool failed = false;
    error.clear();
    for (;;) {
        error = over(chunk, 7);
        if (error) {
            failed = true;
            break;
        }
        if (chunk.empty()) {
            break;
        }
        over_wire.append(chunk.data(), chunk.size());
    }
    CHECK(failed);
    CHECK(error == std::errc::message_size);
    CHECK(over_wire.size() < limit);

    string unlimited_wire;
    auto unlimited = implements::make_gzip_source(repeated(limit + 1, 'x'), 0);
    error.clear();
    for (;;) {
        error = unlimited(chunk, 7);
        if (error || chunk.empty()) {
            break;
        }
        unlimited_wire.append(chunk.data(), chunk.size());
    }
    REQUIRE_FALSE(error);
    string unlimited_decoded;
    REQUIRE_FALSE(decode_gzip(unlimited_wire, unlimited_decoded));
    CHECK(unlimited_decoded == string(limit + 1, 'x'));
}

TEST_CASE("HTTP compressed streams enforce the raw response limit", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    constexpr std::size_t limit = 4096;
    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    config.compression_min_size = 0;
    config.max_response_body_size = limit;
    compression_fixture service(config);
    service.server_.get("/exact", [limit](const request &) { return response{}.source(repeated(limit, 'x')); });
    service.server_.get("/over", [limit](const request &) { return response{}.source(repeated(limit + 1, 'x')); });
    service.server_.get("/ok", [](const request &) { return response{}.body("ok"); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    options.auto_decompress = true;
    options.max_decoded_body_size = 0;
    client agent(service.url, options);

    const auto exact = agent.get("/exact");
    CAPTURE(h2, exact.error().value(), exact.error().message());
    REQUIRE(exact);
    CHECK(exact->status() == http_code::ok);
    CHECK(exact->body() == string(limit, 'x'));
    CHECK(header_count(*exact, "Content-Encoding") == 0);

    const auto over = agent.get("/over");
    CAPTURE(h2, over.error().value(), over.error().message());
    CHECK_FALSE(over);

    const auto recovered = agent.get("/ok");
    CAPTURE(h2, recovered.error().value(), recovered.error().message());
    REQUIRE(recovered);
    CHECK(recovered->status() == http_code::ok);
    CHECK(recovered->body() == "ok");

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP compression preserves strong validators and keeps Vary on conditional responses", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    const string payload(4096, 'v');
    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    compression_fixture service(config);
    service.server_.get("/tag", [payload](const request &incoming) -> response {
        if (incoming.header("If-None-Match") == "\"v1\"") {
            return response{http_code::not_modified}.header("ETag", "\"v1\"").header("Vary", "Origin");
        }
        if (incoming.header("Range") == "bytes=0-9" && incoming.header("If-Range") == "\"v1\"") {
            return response{http_code::partial_content}
                .header("ETag", "\"v1\"")
                .header("Content-Range", "bytes 0-9/4096")
                .body({payload.data(), 10});
        }
        return response{}.header("ETag", "\"v1\"").header("Vary", "Origin").body(payload);
    });
    service.server_.get("/stream", [](const request &) { return response{}.header("ETag", "\"\"").source(repeated(4096, 'v')); });
    service.server_.get("/weak",
                        [payload](const request &) -> response { return response{}.header("ETag", "W/\"v1\"").body(payload); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);

    const auto identity = agent.get("/tag", {{"Accept-Encoding", "identity"}});
    CAPTURE(h2, identity.error().value(), identity.error().message());
    REQUIRE(identity);
    CHECK(identity->body() == payload);
    CHECK(header_first(*identity, "ETag") == "\"v1\"");
    CHECK(header_count(*identity, "Content-Encoding") == 0);
    CHECK(vary_token_count(*identity, "accept-encoding") == 1);
    CHECK(vary_token_count(*identity, "origin") == 1);

    const auto tagged = agent.get("/tag", {{"Accept-Encoding", "gzip"}});
    CAPTURE(h2, tagged.error().value(), tagged.error().message());
    REQUIRE(tagged);
    CHECK(tagged->status() == http_code::ok);
    CHECK(header_count(*tagged, "Content-Encoding") == 0);
    CHECK(header_first(*tagged, "ETag") == "\"v1\"");
    CHECK(header_first(*tagged, "ETag") == header_first(*identity, "ETag"));
    CHECK(vary_token_count(*tagged, "accept-encoding") == 1);
    CHECK(vary_token_count(*tagged, "origin") == 1);
    CHECK(tagged->body() == payload);

    const auto rejected = agent.get("/tag", {{"Accept-Encoding", "gzip, identity;q=0"}});
    REQUIRE(rejected);
    CHECK(rejected->status() == http_code::not_acceptable);
    CHECK(rejected->body().empty());

    const auto stream = agent.get("/stream", {{"Accept-Encoding", "gzip"}});
    REQUIRE(stream);
    CHECK(stream->body() == payload);
    CHECK(header_first(*stream, "ETag") == "\"\"");
    CHECK(header_count(*stream, "Content-Encoding") == 0);
    CHECK(vary_token_count(*stream, "accept-encoding") == 1);

    const auto range =
        agent.get("/tag", {{"Accept-Encoding", "gzip"}, {"Range", "bytes=0-9"}, {"If-Range", header_first(*tagged, "ETag")}});
    REQUIRE(range);
    CHECK(range->status() == http_code::partial_content);
    CHECK(range->body() == payload.substr(0, 10));
    CHECK(header_first(*range, "ETag") == "\"v1\"");
    CHECK(header_first(*range, "Content-Range") == "bytes 0-9/4096");
    CHECK(header_count(*range, "Content-Encoding") == 0);
    CHECK(vary_token_count(*range, "accept-encoding") == 1);

    header_fields identity_conditional{{"Accept-Encoding", "identity"}};
    identity_conditional.push_back({"If-None-Match", header_first(*identity, "ETag")});
    const auto identity_304 = agent.get("/tag", identity_conditional);
    CAPTURE(h2, identity_304.error().value(), identity_304.error().message());
    REQUIRE(identity_304);
    CHECK(identity_304->status() == http_code::not_modified);
    CHECK(identity_304->body().empty());
    CHECK(header_first(*identity_304, "ETag") == header_first(*identity, "ETag"));
    CHECK(header_count(*identity_304, "Content-Encoding") == 0);
    CHECK(vary_token_count(*identity_304, "accept-encoding") == 1);
    CHECK(vary_token_count(*identity_304, "origin") == 1);

    header_fields gzip_conditional{{"Accept-Encoding", "gzip"}};
    gzip_conditional.push_back({"If-None-Match", header_first(*tagged, "ETag")});
    const auto gzip_304 = agent.get("/tag", gzip_conditional);
    CAPTURE(h2, gzip_304.error().value(), gzip_304.error().message());
    REQUIRE(gzip_304);
    CHECK(gzip_304->status() == http_code::not_modified);
    CHECK(gzip_304->body().empty());
    CHECK(header_first(*gzip_304, "ETag") == header_first(*tagged, "ETag"));
    CHECK(header_first(*gzip_304, "ETag") == header_first(*identity_304, "ETag"));
    CHECK(header_count(*gzip_304, "Content-Encoding") == 0);
    CHECK(vary_token_count(*gzip_304, "accept-encoding") == 1);
    CHECK(vary_token_count(*gzip_304, "origin") == 1);

    const auto head = agent.head("/tag", {{"Accept-Encoding", "gzip"}});
    CAPTURE(h2, head.error().value(), head.error().message());
    REQUIRE(head);
    CHECK(head->status() == http_code::ok);
    CHECK(head->body().empty());
    CHECK(header_count(*head, "Content-Encoding") == 0);
    CHECK(header_first(*head, "ETag") == "\"v1\"");
    CHECK(vary_token_count(*head, "accept-encoding") == 1);

    const auto weak = agent.get("/weak", {{"Accept-Encoding", "gzip"}});
    CAPTURE(h2, weak.error().value(), weak.error().message());
    REQUIRE(weak);
    CHECK(header_first(*weak, "Content-Encoding") == "gzip");
    CHECK(header_first(*weak, "ETag") == "W/\"v1\"");
    CHECK(vary_token_count(*weak, "accept-encoding") == 1);
    string weak_unpacked;
    REQUIRE_FALSE(decode_gzip({weak->body().data(), weak->body().size()}, weak_unpacked));
    CHECK(weak_unpacked == payload);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP compression keeps weak validators consistent across thresholds", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    struct threshold_case {
        const char *path;
        std::size_t size;
        bool compressed;
    };
    const threshold_case cases[] = {
        {"/below", 1023u, false},
        {"/exact", 1024u, true},
        {"/above", 1025u, true},
    };

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    config.compression_min_size = 1024;
    compression_fixture service(config);
    for (const auto &item: cases) {
        const string payload(item.size, 't');
        service.server_.get(item.path, [payload](const request &incoming) -> response {
            if (incoming.header("If-None-Match") == "W/\"threshold\"") {
                return response{http_code::not_modified}.header("ETag", "W/\"threshold\"");
            }
            return response{}.header("ETag", "W/\"threshold\"").body(payload);
        });
    }
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);

    for (const auto &item: cases) {
        CAPTURE(h2, item.path, item.size, item.compressed);
        const string payload(item.size, 't');

        const auto identity = agent.get(item.path, {{"Accept-Encoding", "identity"}});
        REQUIRE(identity);
        CHECK(identity->status() == http_code::ok);
        CHECK(identity->body() == payload);
        CHECK(header_first(*identity, "ETag") == "W/\"threshold\"");
        CHECK(header_count(*identity, "Content-Encoding") == 0);
        CHECK(vary_token_count(*identity, "accept-encoding") == 1);

        const auto compressed = agent.get(item.path, {{"Accept-Encoding", "gzip"}});
        REQUIRE(compressed);
        CHECK(compressed->status() == http_code::ok);
        CHECK(header_first(*compressed, "ETag") == "W/\"threshold\"");
        CHECK(vary_token_count(*compressed, "accept-encoding") == 1);
        if (item.compressed) {
            CHECK(header_first(*compressed, "Content-Encoding") == "gzip");
            string unpacked;
            REQUIRE_FALSE(decode_gzip({compressed->body().data(), compressed->body().size()}, unpacked));
            CHECK(unpacked == payload);
        } else {
            CHECK(header_count(*compressed, "Content-Encoding") == 0);
            CHECK(compressed->body() == payload);
        }

        const auto compressed_head = agent.head(item.path, {{"Accept-Encoding", "gzip"}});
        REQUIRE(compressed_head);
        CHECK(compressed_head->status() == http_code::ok);
        CHECK(compressed_head->body().empty());
        CHECK(header_first(*compressed_head, "ETag") == "W/\"threshold\"");
        CHECK(vary_token_count(*compressed_head, "accept-encoding") == 1);
        if (item.compressed) {
            CHECK(header_first(*compressed_head, "Content-Encoding") == "gzip");
        } else {
            CHECK(header_count(*compressed_head, "Content-Encoding") == 0);
        }

        header_fields identity_conditional{{"Accept-Encoding", "identity"}};
        identity_conditional.push_back({"If-None-Match", header_first(*identity, "ETag")});
        const auto identity_304 = agent.get(item.path, identity_conditional);
        REQUIRE(identity_304);
        CHECK(identity_304->status() == http_code::not_modified);
        CHECK(identity_304->body().empty());
        CHECK(header_first(*identity_304, "ETag") == "W/\"threshold\"");
        CHECK(header_count(*identity_304, "Content-Encoding") == 0);
        CHECK(vary_token_count(*identity_304, "accept-encoding") == 1);

        header_fields gzip_conditional{{"Accept-Encoding", "gzip"}};
        gzip_conditional.push_back({"If-None-Match", header_first(*compressed, "ETag")});
        const auto gzip_304 = agent.get(item.path, gzip_conditional);
        REQUIRE(gzip_304);
        CHECK(gzip_304->status() == http_code::not_modified);
        CHECK(gzip_304->body().empty());
        CHECK(header_first(*gzip_304, "ETag") == "W/\"threshold\"");
        CHECK(header_first(*gzip_304, "ETag") == header_first(*identity_304, "ETag"));
        CHECK(header_count(*gzip_304, "Content-Encoding") == 0);
        CHECK(vary_token_count(*gzip_304, "accept-encoding") == 1);
    }

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP compression negotiates existing representations and excluded responses", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    const string body(2048, 'e');
    string encoded;
    REQUIRE_FALSE(encode_gzip({body.data(), body.size()}, encoded));
    REQUIRE(encoded.size() > 10);
    const string prefix(encoded.data(), 10);
    string partial_range("bytes 0-9/");
    partial_range += decimal_size(encoded.size());

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    config.compression_min_size = 0;
    compression_fixture service(config);
    service.server_.get("/encoded", [encoded](const request &) {
        return response{}.header("Content-Encoding", "gzip").body({encoded.data(), encoded.size()});
    });
    service.server_.get("/encoded-vary", [encoded](const request &) {
        return response{}.header("Content-Encoding", "gzip").header("Vary", "Origin").body({encoded.data(), encoded.size()});
    });
    service.server_.get(
        "/br", [body](const request &) { return response{}.header("Content-Encoding", "br").body({body.data(), body.size()}); });
    service.server_.get("/sse", [body](const request &) {
        return response{}.header("ETag", "\"events\"").header("Content-Type", "text/event-stream").body({body.data(), body.size()});
    });
    service.server_.get("/partial", [prefix, partial_range](const request &) {
        return response{http_code::partial_content}
            .header("ETag", "\"encoded\"")
            .header("Content-Range", {partial_range.data(), partial_range.size()})
            .header("Content-Encoding", "gzip")
            .body({prefix.data(), prefix.size()});
    });
    service.server_.get("/content-range", [body](const request &) {
        return response{}.header("Content-Range", "bytes 0-1/2").body({body.data(), body.size()});
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);
    const header_fields gzip_header{{"Accept-Encoding", "gzip"}};

    const auto encoded_gzip = agent.get("/encoded", gzip_header);
    CAPTURE(h2, encoded_gzip.error().value(), encoded_gzip.error().message());
    REQUIRE(encoded_gzip);
    CHECK(encoded_gzip->status() == http_code::ok);
    CHECK(header_first(*encoded_gzip, "Content-Encoding") == "gzip");
    CHECK(encoded_gzip->body() == encoded);
    CHECK(vary_token_count(*encoded_gzip, "accept-encoding") == 1);

    const auto encoded_x_gzip = agent.get("/encoded", {{"Accept-Encoding", "x-gzip"}});
    CAPTURE(h2, encoded_x_gzip.error().value(), encoded_x_gzip.error().message());
    REQUIRE(encoded_x_gzip);
    CHECK(encoded_x_gzip->status() == http_code::ok);
    CHECK(encoded_x_gzip->body() == encoded);
    CHECK(vary_token_count(*encoded_x_gzip, "accept-encoding") == 1);

    const auto encoded_identity = agent.get("/encoded", {{"Accept-Encoding", "identity"}});
    CAPTURE(h2, encoded_identity.error().value(), encoded_identity.error().message());
    REQUIRE(encoded_identity);
    CHECK(encoded_identity->status() == http_code::not_acceptable);
    CHECK(encoded_identity->body().empty());
    CHECK(header_count(*encoded_identity, "Content-Encoding") == 0);

    const auto encoded_blocked = agent.get("/encoded", {{"Accept-Encoding", "gzip;q=0, identity"}});
    CAPTURE(h2, encoded_blocked.error().value(), encoded_blocked.error().message());
    REQUIRE(encoded_blocked);
    CHECK(encoded_blocked->status() == http_code::not_acceptable);

    const auto encoded_denied = agent.get("/encoded", {{"Accept-Encoding", "*;q=0"}});
    CAPTURE(h2, encoded_denied.error().value(), encoded_denied.error().message());
    REQUIRE(encoded_denied);
    CHECK(encoded_denied->status() == http_code::not_acceptable);

    const auto encoded_absent = agent.get("/encoded");
    CAPTURE(h2, encoded_absent.error().value(), encoded_absent.error().message());
    REQUIRE(encoded_absent);
    CHECK(encoded_absent->status() == http_code::ok);
    CHECK(header_first(*encoded_absent, "Content-Encoding") == "gzip");
    CHECK(encoded_absent->body() == encoded);
    CHECK(vary_token_count(*encoded_absent, "accept-encoding") == 1);

    const auto encoded_vary = agent.get("/encoded-vary", gzip_header);
    CAPTURE(h2, encoded_vary.error().value(), encoded_vary.error().message());
    REQUIRE(encoded_vary);
    CHECK(encoded_vary->status() == http_code::ok);
    CHECK(header_first(*encoded_vary, "Content-Encoding") == "gzip");
    CHECK(encoded_vary->body() == encoded);
    CHECK(vary_token_count(*encoded_vary, "accept-encoding") == 1);
    CHECK(vary_token_count(*encoded_vary, "origin") == 1);

    const auto br_allowed = agent.get("/br", {{"Accept-Encoding", "br"}});
    CAPTURE(h2, br_allowed.error().value(), br_allowed.error().message());
    REQUIRE(br_allowed);
    CHECK(br_allowed->status() == http_code::ok);
    CHECK(header_first(*br_allowed, "Content-Encoding") == "br");
    CHECK(br_allowed->body() == body);
    CHECK(vary_token_count(*br_allowed, "accept-encoding") == 1);

    const auto br_rejected = agent.get("/br", {{"Accept-Encoding", "gzip, identity"}});
    CAPTURE(h2, br_rejected.error().value(), br_rejected.error().message());
    REQUIRE(br_rejected);
    CHECK(br_rejected->status() == http_code::not_acceptable);

    const auto sse_allowed = agent.get("/sse", gzip_header);
    CAPTURE(h2, sse_allowed.error().value(), sse_allowed.error().message());
    REQUIRE(sse_allowed);
    CHECK(sse_allowed->status() == http_code::ok);
    CHECK(header_first(*sse_allowed, "ETag") == "\"events\"");
    CHECK(header_count(*sse_allowed, "Content-Encoding") == 0);
    CHECK(sse_allowed->body() == body);
    CHECK(vary_token_count(*sse_allowed, "accept-encoding") == 1);

    const auto sse_rejected = agent.get("/sse", {{"Accept-Encoding", "gzip, identity;q=0"}});
    CAPTURE(h2, sse_rejected.error().value(), sse_rejected.error().message());
    REQUIRE(sse_rejected);
    CHECK(sse_rejected->status() == http_code::not_acceptable);

    const auto sse_star_rejected = agent.get("/sse", {{"Accept-Encoding", "*;q=0"}});
    CAPTURE(h2, sse_star_rejected.error().value(), sse_star_rejected.error().message());
    REQUIRE(sse_star_rejected);
    CHECK(sse_star_rejected->status() == http_code::not_acceptable);

    const auto partial_allowed = agent.get("/partial", gzip_header);
    CAPTURE(h2, partial_allowed.error().value(), partial_allowed.error().message());
    REQUIRE(partial_allowed);
    CHECK(partial_allowed->status() == http_code::partial_content);
    CHECK(partial_allowed->body() == prefix);
    CHECK(header_first(*partial_allowed, "ETag") == "\"encoded\"");
    CHECK(header_first(*partial_allowed, "Content-Encoding") == "gzip");
    CHECK(header_first(*partial_allowed, "Content-Range") == partial_range);
    CHECK(vary_token_count(*partial_allowed, "accept-encoding") == 1);

    const auto partial_rejected = agent.get("/partial", {{"Accept-Encoding", "identity"}});
    CAPTURE(h2, partial_rejected.error().value(), partial_rejected.error().message());
    REQUIRE(partial_rejected);
    CHECK(partial_rejected->status() == http_code::not_acceptable);

    const auto content_range_allowed = agent.get("/content-range", gzip_header);
    CAPTURE(h2, content_range_allowed.error().value(), content_range_allowed.error().message());
    REQUIRE(content_range_allowed);
    CHECK(content_range_allowed->status() == http_code::ok);
    CHECK(header_count(*content_range_allowed, "Content-Encoding") == 0);
    CHECK(content_range_allowed->body() == body);
    CHECK(header_first(*content_range_allowed, "Content-Range") == "bytes 0-1/2");
    CHECK(vary_token_count(*content_range_allowed, "accept-encoding") == 1);

    const auto content_range_rejected = agent.get("/content-range", {{"Accept-Encoding", "gzip, identity;q=0"}});
    CAPTURE(h2, content_range_rejected.error().value(), content_range_rejected.error().message());
    REQUIRE(content_range_rejected);
    CHECK(content_range_rejected->status() == http_code::not_acceptable);

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP compression keeps encoded validators consistent for conditional requests", "[compression]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        h2 = true;
    }

    const string payload(2048, 'e');
    string encoded;
    REQUIRE_FALSE(encode_gzip({payload.data(), payload.size()}, encoded));

    server_options config;
    config.protocol = protocol_for(h2);
    config.enable_compression = true;
    config.compression_min_size = 0;
    compression_fixture service(config);
    service.server_.get("/encoded-304-with-ce", [encoded](const request &incoming) -> response {
        if (incoming.header("If-None-Match") == "\"encoded\"") {
            return response{http_code::not_modified}.header("ETag", "\"encoded\"").header("Content-Encoding", "gzip");
        }
        return response{}.header("ETag", "\"encoded\"").header("Content-Encoding", "gzip").body({encoded.data(), encoded.size()});
    });
    service.server_.get("/encoded-304-without-ce", [encoded](const request &incoming) -> response {
        if (incoming.header("If-None-Match") == "\"encoded\"") {
            return response{http_code::not_modified}.header("ETag", "\"encoded\"");
        }
        return response{}.header("ETag", "\"encoded\"").header("Content-Encoding", "gzip").body({encoded.data(), encoded.size()});
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{10};
    client agent(service.url, options);

    const char *paths[] = {"/encoded-304-with-ce", "/encoded-304-without-ce"};
    for (std::size_t index = 0; index < 2; ++index) {
        const char *path = paths[index];
        CAPTURE(h2, path);

        const auto full = agent.get(path, {{"Accept-Encoding", "gzip"}});
        REQUIRE(full);
        CHECK(full->status() == http_code::ok);
        CHECK(header_first(*full, "Content-Encoding") == "gzip");
        CHECK(full->body() == encoded);
        CHECK(header_first(*full, "ETag") == "\"encoded\"");
        CHECK(vary_token_count(*full, "accept-encoding") == 1);

        const auto head = agent.head(path, {{"Accept-Encoding", "gzip"}});
        REQUIRE(head);
        CHECK(head->status() == http_code::ok);
        CHECK(head->body().empty());
        CHECK(header_first(*head, "Content-Encoding") == "gzip");
        CHECK(header_first(*head, "ETag") == "\"encoded\"");
        CHECK(vary_token_count(*head, "accept-encoding") == 1);

        header_fields conditional{{"Accept-Encoding", "gzip"}};
        conditional.push_back({"If-None-Match", header_first(*full, "ETag")});
        const auto not_modified = agent.get(path, conditional);
        REQUIRE(not_modified);
        CHECK(not_modified->status() == http_code::not_modified);
        CHECK(not_modified->body().empty());
        CHECK(header_first(*not_modified, "ETag") == "\"encoded\"");
        CHECK(vary_token_count(*not_modified, "accept-encoding") == 1);
        if (index == 0) {
            CHECK(header_count(*not_modified, "Content-Encoding") == 1);
        } else {
            CHECK(header_count(*not_modified, "Content-Encoding") == 0);
        }
    }

    service.stop();
    CHECK_FALSE(service.error);
}

TEST_CASE("HTTP compression codec exposes reusable raw deflate streams", "[compression]") {
    implements::deflate_stream deflater{implements::raw_deflate_window_bits};
    implements::inflate_stream inflater{implements::raw_deflate_window_bits};
    REQUIRE_FALSE(deflater.error());
    REQUIRE_FALSE(inflater.error());

    string decoded;
    std::size_t total = 0;
    body_sink collect = [&decoded](const string_view bytes) -> std::error_code {
        decoded.append(bytes.data(), bytes.size());
        return {};
    };
    body_sink forward = [&inflater, &collect, &total](const string_view bytes) -> std::error_code {
        return inflater.write(bytes, collect, 0, total);
    };

    const string first = "first raw deflate block";
    const string second = "second raw deflate block";
    string expected = first;
    expected += second;
    REQUIRE_FALSE(deflater.write(first, forward, true));
    REQUIRE_FALSE(deflater.write(second, forward, true));
    CHECK(decoded == expected);
    CHECK_FALSE(inflater.finished());

    REQUIRE_FALSE(deflater.finish(forward));
    CHECK(inflater.finished());
    CHECK(decoded == expected);
    CHECK(total == expected.size());

    REQUIRE_FALSE(deflater.reset());
    REQUIRE_FALSE(inflater.reset());
    decoded.clear();
    total = 0;
    const string third = "reset raw deflate block";
    REQUIRE_FALSE(deflater.write(third, forward, true));
    CHECK(decoded == third);
    REQUIRE_FALSE(deflater.finish(forward));
    CHECK(inflater.finished());
    CHECK(decoded == third);
}
#endif
