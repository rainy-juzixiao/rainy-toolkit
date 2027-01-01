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
#include <cstddef>
#include <cstdint>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/url.hpp>
#include <rainy/networking/websocket.hpp>
#include <rainy/networking/websocket/async_client.hpp>
#include <rainy/networking/websocket/implements/frame.hpp>
#include <rainy/networking/websocket/implements/h1_transport.hpp>
#include <rainy/networking/websocket/implements/h2_transport.hpp>
#include <rainy/networking/websocket/implements/handshake.hpp>
#include <rainy/networking/websocket/implements/permessage_deflate.hpp>
#include <system_error>
#if RAINY_HAS_COMPRESSION
#include <zlib.h>
#endif

namespace {
    using namespace rainy::networking::websocket;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::foundation::io::net::implements::after;

    rain_fn make_url(const std::uint16_t port) -> string {
        char digits[5];
        const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
        string output("ws://127.0.0.1:");
        output.append(digits, static_cast<std::size_t>(converted.ptr - digits));
        output += "/";
        return output;
    }

    rain_fn local_server_options() -> server_options {
        server_options options;
        options.host = "127.0.0.1";
        options.idle_timeout = std::chrono::seconds{2};
        options.shutdown_timeout = std::chrono::seconds{1};
        return options;
    }

    rain_fn echo(std::error_code error, server::connection &connection) -> void {
        message input;
        while (!error && connection.receive(input)) {
            if (!connection.send(input.type, input.data)) {
                break;
            }
        }
    }

    class running_server {
    public:
        explicit running_server(server_options options = local_server_options()) : service{rainy::utility::move(options)} {
        }

        ~running_server() {
            stop();
        }

        rain_fn start(server::handler_type callback) -> void {
            REQUIRE_FALSE(service.bind());
            port = service.local_address().port;
            REQUIRE(port != 0);
            worker_.start(
                [this, handler = rainy::utility::move(callback)]() mutable { error = service.serve(rainy::utility::move(handler)); });
        }

        rain_fn stop() -> void {
            if (worker_.joinable()) {
                service.stop();
                worker_.join();
            }
        }

        server service;
        std::uint16_t port{};
        std::error_code error;

    private:
        rainy::foundation::concurrency::thread worker_;
    };

    class raw_h1_server {
    public:
        template <typename Fx>
        explicit raw_h1_server(Fx handler) {
            rainy::foundation::io::net::implements::transport_address address;
            REQUIRE_FALSE(listener_.bind({"127.0.0.1", 0}, address));
            port = address.port;
            worker_.start([this, callback = rainy::utility::move(handler)]() mutable {
                rainy::networking::http::http1::connection peer;
                error = listener_.accept(peer, stop_, after(std::chrono::seconds{3}));
                if (!error) {
                    peer.set_deadline(after(std::chrono::seconds{3}));
                    peer.set_cancel_flag(stop_);
                    error = callback(peer);
                }
            });
        }

        ~raw_h1_server() {
            stop_.store(true);
            join();
        }

        rain_fn join() -> void {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        std::uint16_t port{};
        std::error_code error;

    private:
        rainy::core::concurrency::atomic<bool> stop_{false};
        rainy::foundation::io::net::implements::deadline_listener listener_;
        rainy::foundation::concurrency::thread worker_;
    };

    rain_fn write_bytes(rainy::networking::http::http1::connection &peer, const string_view bytes) -> std::error_code {
        std::error_code error;
        const auto count = rainy::foundation::io::write(peer, rainy::foundation::io::const_buffer{bytes.data(), bytes.size()}, error);
        return !error && count != bytes.size() ? std::make_error_code(std::errc::io_error) : error;
    }

    rain_fn read_request(rainy::networking::http::http1::connection &peer, rainy::networking::http::request &request)
        -> std::error_code {
        std::error_code error;
        const auto head = peer.input.head(peer, error, 65536);
        if (error) {
            return error;
        }
        std::size_t length{};
        bool chunked{};
        if (!rainy::networking::http::http1::parse_request_head(head, request, length, chunked, error)) {
            return error ? error : std::make_error_code(std::errc::protocol_error);
        }
        return {};
    }

    rain_fn write_upgrade(rainy::networking::http::http1::connection &peer, const rainy::networking::http::request &request,
                          const string_view extensions) -> std::error_code {
        string reply = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: upgrade\r\nSec-WebSocket-Accept: ";
        reply += implements::accept_key(request.header("Sec-WebSocket-Key"));
        reply += "\r\n";
        if (!extensions.empty()) {
            reply += "Sec-WebSocket-Extensions: ";
            reply.append(extensions.data(), extensions.size());
            reply += "\r\n";
        }
        reply += "\r\n";
        return write_bytes(peer, reply);
    }

    rain_fn connect_raw(rainy::networking::http::http1::connection &peer, const std::uint16_t port, const string_view extensions)
        -> std::error_code {
        peer.set_deadline(after(std::chrono::seconds{3}));
        if (const auto error = peer.connect("127.0.0.1", port)) {
            return error;
        }
        string request =
            "GET / HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n";
        if (!extensions.empty()) {
            request += "Sec-WebSocket-Extensions: ";
            request.append(extensions.data(), extensions.size());
            request += "\r\n";
        }
        request += "\r\n";
        return write_bytes(peer, request);
    }

    rain_fn read_response(rainy::networking::http::http1::connection &peer, rainy::networking::http::response &response)
        -> std::error_code {
        std::error_code error;
        const auto head = peer.input.head(peer, error, 65536);
        if (error) {
            return error;
        }
        std::size_t length{};
        rainy::networking::http::http1::response_framing framing{};
        if (!rainy::networking::http::http1::parse_response_head(head, response, length, framing, "GET", error)) {
            return error ? error : std::make_error_code(std::errc::protocol_error);
        }
        return {};
    }

    rain_fn ascii_equal(const string_view left, const string_view right) noexcept -> bool {
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t index = 0; index < left.size(); ++index) {
            char a = left[index];
            char b = right[index];
            if (a >= 'A' && a <= 'Z') {
                a = static_cast<char>(a + ('a' - 'A'));
            }
            if (b >= 'A' && b <= 'Z') {
                b = static_cast<char>(b + ('a' - 'A'));
            }
            if (a != b) {
                return false;
            }
        }
        return true;
    }

    rain_fn find_header(const rainy::networking::http::header_fields &fields, const string_view name) -> string_view {
        for (const auto &field: fields) {
            if (ascii_equal(field.name, name)) {
                return field.value;
            }
        }
        return {};
    }

    rain_fn close_body(const close_code code) -> string {
        const auto status = static_cast<std::uint16_t>(code);
        string bytes;
        bytes += static_cast<char>(status >> 8);
        bytes += static_cast<char>(status);
        return bytes;
    }

    rain_fn raw_send_frame(implements::message_channel &channel, const implements::opcode code, const string_view payload,
                           const bool mask, const bool final, const unsigned char reserved) -> std::error_code {
        string output;
        unsigned char first = static_cast<unsigned char>(code);
        if (final) {
            first |= 0x80u;
        }
        first |= reserved;
        output += static_cast<char>(first);
        const auto size = payload.size();
        const auto flag = mask ? 0x80u : 0u;
        if (size <= 125) {
            output += static_cast<char>(flag | size);
        } else if (size <= 65535) {
            output += static_cast<char>(flag | 126u);
            output += static_cast<char>(size >> 8);
            output += static_cast<char>(size);
        } else {
            output += static_cast<char>(flag | 127u);
            for (int shift = 56; shift >= 0; shift -= 8) {
                output += static_cast<char>(size >> shift);
            }
        }
        if (mask) {
            const unsigned char key[4] = {0x12, 0x34, 0x56, 0x78};
            output.append(reinterpret_cast<const char *>(key), sizeof(key));
            for (std::size_t index = 0; index < payload.size(); ++index) {
                output += static_cast<char>(static_cast<unsigned char>(payload[index]) ^ key[index % sizeof(key)]);
            }
        } else {
            output.append(payload.data(), payload.size());
        }
        std::error_code error;
        const auto written =
            rainy::foundation::io::write(channel, rainy::foundation::io::const_buffer{output.data(), output.size()}, error);
        return !error && written != output.size() ? std::make_error_code(std::errc::io_error) : error;
    }

#if RAINY_HAS_COMPRESSION
    rain_fn zlib_decompress(const string_view compressed) -> string {
        string wire;
        wire.append(compressed.data(), compressed.size());
        wire += static_cast<char>(0);
        wire += static_cast<char>(0);
        wire += static_cast<char>(0xff);
        wire += static_cast<char>(0xff);
        z_stream stream{};
        REQUIRE(inflateInit2(&stream, -15) == Z_OK);
        stream.next_in = reinterpret_cast<Bytef *>(wire.data());
        stream.avail_in = static_cast<uInt>(wire.size());
        string output;
        unsigned char buffer[4096];
        for (;;) {
            stream.next_out = buffer;
            stream.avail_out = static_cast<uInt>(sizeof(buffer));
            const int result = inflate(&stream, Z_NO_FLUSH);
            REQUIRE((result == Z_OK || result == Z_STREAM_END));
            output.append(reinterpret_cast<const char *>(buffer), sizeof(buffer) - stream.avail_out);
            if (result == Z_STREAM_END || (stream.avail_in == 0 && stream.avail_out != 0)) {
                break;
            }
        }
        inflateEnd(&stream);
        return output;
    }

    rain_fn zlib_compress(const string_view input) -> string {
        z_stream stream{};
        REQUIRE(deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK);
        stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data()));
        stream.avail_in = static_cast<uInt>(input.size());
        string output;
        unsigned char buffer[4096];
        for (;;) {
            stream.next_out = buffer;
            stream.avail_out = static_cast<uInt>(sizeof(buffer));
            const int result = deflate(&stream, Z_SYNC_FLUSH);
            REQUIRE((result == Z_OK || result == Z_STREAM_END));
            output.append(reinterpret_cast<const char *>(buffer), sizeof(buffer) - stream.avail_out);
            if (stream.avail_out != 0) {
                break;
            }
        }
        deflateEnd(&stream);
        REQUIRE(output.size() >= 4);
        output.erase(output.size() - 4, 4);
        return output;
    }

    rain_fn compressed_of(const string_view input) -> string {
        implements::permessage_deflate_encoder encoder;
        string output;
        REQUIRE_FALSE(encoder.compress(input, output));
        return output;
    }
#endif
}

#if RAINY_HAS_COMPRESSION
TEST_CASE("WebSocket permessage-deflate matches RFC 7692 vectors and zlib", "[websocket-deflate]") {
    constexpr string_view hello_vector{"\xf2\x48\xcd\xc9\xc9\x07\x00", 7};
    constexpr string_view empty_vector{"\x00", 1};
    implements::permessage_deflate_encoder encoder;
    implements::permessage_deflate_decoder decoder;
    string compressed;
    REQUIRE_FALSE(encoder.compress("Hello", compressed));
    CHECK(string_view{compressed} == hello_vector);
    REQUIRE_FALSE(encoder.compress("", compressed));
    CHECK(string_view{compressed} == empty_vector);
    REQUIRE_FALSE(encoder.compress("Hello", compressed));
    CHECK(string_view{compressed} == hello_vector);
    CHECK(encoder.ready());
    CHECK_FALSE(encoder.error());

    string decoded;
    REQUIRE_FALSE(decoder.decompress(hello_vector, decoded, 5));
    CHECK(decoded == "Hello");
    REQUIRE_FALSE(decoder.decompress(empty_vector, decoded, 0));
    CHECK(decoded.empty());
    REQUIRE_FALSE(decoder.decompress(zlib_compress("zlib cross check"), decoded, 64));
    CHECK(decoded == "zlib cross check");
    REQUIRE_FALSE(decoder.decompress(compressed_of("encoder cross check"), decoded, 64));
    CHECK(decoded == "encoder cross check");

    CHECK(zlib_decompress(hello_vector) == "Hello");
    CHECK(zlib_decompress(compressed_of("zlib reads encoder output")) == "zlib reads encoder output");
    string large(70000, 'q');
    large[17] = '\0';
    const auto zlib_large = zlib_compress(large);
    implements::permessage_deflate_decoder large_decoder;
    string large_decoded;
    REQUIRE_FALSE(large_decoder.decompress(zlib_large, large_decoded, large.size()));
    CHECK(large_decoded == large);
}

TEST_CASE("WebSocket DEFLATE requires a complete flush boundary", "[websocket-deflate]") {
    const auto wire = compressed_of("Hello");
    REQUIRE(wire.size() > 1);
    string decoded;
    implements::permessage_deflate_decoder short_decoder;
    CHECK(short_decoder.decompress(wire.substr(0, wire.size() - 1), decoded, 64) == std::errc::protocol_error);
    CHECK(decoded.empty());
    implements::permessage_deflate_decoder missing_decoder;
    CHECK(missing_decoder.decompress("", decoded, 64) == std::errc::protocol_error);

    implements::permessage_deflate_decoder valid_decoder;
    const string exact(16384, 'v');
    REQUIRE_FALSE(valid_decoder.decompress(compressed_of(exact), decoded, exact.size()));
    CHECK(decoded == exact);
    const string_view final_block{"\xf3\x48\xcd\xc9\xc9\x07\x00\x00", 8};
    REQUIRE_FALSE(valid_decoder.decompress(final_block, decoded, 5));
    CHECK(decoded == "Hello");
}

TEST_CASE("WebSocket permessage-deflate decoder enforces its own output limit", "[websocket-deflate]") {
    implements::permessage_deflate_encoder encoder;
    implements::permessage_deflate_decoder decoder;
    string compressed;
    string bomb(4096, 'z');
    REQUIRE_FALSE(encoder.compress(bomb, compressed));
    string decoded;
    CHECK(decoder.decompress(compressed, decoded, 4095) == std::errc::message_size);
    CHECK_FALSE(decoder.ready());
    CHECK(decoder.error() == std::errc::message_size);
    CHECK(decoder.decompress(compressed, decoded, 4096) == std::errc::message_size);

    implements::permessage_deflate_decoder small_decoder;
    REQUIRE_FALSE(encoder.compress("x", compressed));
    CHECK(small_decoder.decompress(compressed, decoded, 0) == std::errc::message_size);
    implements::permessage_deflate_decoder empty_decoder;
    REQUIRE_FALSE(encoder.compress("", compressed));
    CHECK_FALSE(empty_decoder.decompress(compressed, decoded, 0));
    CHECK(decoded.empty());

    implements::permessage_deflate_decoder corrupt_decoder;
    string corrupt;
    corrupt += static_cast<char>(0xff);
    corrupt += static_cast<char>(0xff);
    corrupt += static_cast<char>(0xff);
    CHECK(corrupt_decoder.decompress(corrupt, decoded, 64) == std::errc::protocol_error);
    CHECK_FALSE(corrupt_decoder.ready());

    implements::permessage_deflate_decoder truncated_decoder;
    string long_text;
    for (unsigned index = 0; index < 64; ++index) {
        long_text += "truncated permessage deflate payload phrase ";
    }
    REQUIRE_FALSE(encoder.compress(long_text, compressed));
    const auto truncated = compressed.substr(0, compressed.size() / 2);
    CHECK(truncated_decoder.decompress(truncated, decoded, 65536) == std::errc::protocol_error);
}

TEST_CASE("WebSocket permessage-deflate negotiates only the no-context-takeover subset", "[websocket-deflate]") {
    auto fields_for = [](const string_view value) {
        rainy::networking::http::header_fields fields;
        fields.push_back({"Sec-WebSocket-Extensions", value});
        return fields;
    };
    bool accepted = true;
    const auto valid = fields_for("permessage-deflate; client_no_context_takeover; server_no_context_takeover");
    CHECK(implements::client_accepts_permessage_deflate(valid, true, accepted));
    CHECK(accepted);
    CHECK(implements::server_accepts_permessage_deflate(valid, true));
    CHECK(implements::client_accepts_permessage_deflate(
        fields_for(" permessage-deflate ; server_no_context_takeover ; client_no_context_takeover "), true, accepted));
    CHECK(accepted);
    CHECK(implements::client_accepts_permessage_deflate(
        fields_for("PerMessage-Deflate; Client_No_Context_Takeover; SERVER_NO_CONTEXT_TAKEOVER"), true, accepted));
    CHECK(accepted);
    CHECK(implements::server_accepts_permessage_deflate(
        fields_for("permessage-deflate; server_no_context_takeover; client_no_context_takeover"), true));

    rainy::networking::http::header_fields none;
    accepted = true;
    CHECK(implements::client_accepts_permessage_deflate(none, true, accepted));
    CHECK_FALSE(accepted);
    CHECK_FALSE(implements::client_accepts_permessage_deflate(valid, false, accepted));
    CHECK_FALSE(accepted);
    CHECK_FALSE(implements::server_accepts_permessage_deflate(none, true));
    CHECK_FALSE(implements::server_accepts_permessage_deflate(valid, false));

    const char *invalid[] = {
        "x-foo",
        "",
        " ",
        "permessage-deflate",
        "permessage-deflate; client_no_context_takeover",
        "permessage-deflate; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; unknown",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; client_max_window_bits",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; client_max_window_bits=10",
        "permessage-deflate; client_no_context_takeover; client_no_context_takeover; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover=1",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover,",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover, permessage-deflate; "
        "client_no_context_takeover; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover, x-foo",
    };
    for (const auto *value: invalid) {
        const auto fields = fields_for(value);
        accepted = true;
        CHECK_FALSE(implements::client_accepts_permessage_deflate(fields, true, accepted));
        CHECK_FALSE(accepted);
        CHECK_FALSE(implements::server_accepts_permessage_deflate(fields, true));
    }

    rainy::networking::http::header_fields duplicate_headers;
    duplicate_headers.push_back({"Sec-WebSocket-Extensions", implements::permessage_deflate_response()});
    duplicate_headers.push_back({"Sec-WebSocket-Extensions", implements::permessage_deflate_response()});
    accepted = true;
    CHECK_FALSE(implements::client_accepts_permessage_deflate(duplicate_headers, true, accepted));
    CHECK_FALSE(implements::server_accepts_permessage_deflate(duplicate_headers, true));
}

TEST_CASE("WebSocket H1 permessage-deflate exchanges text, binary, and empty messages", "[websocket-deflate]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    CHECK_FALSE(agent.negotiated_permessage_deflate());
    REQUIRE(agent.connect(make_url(fixture.port)));
    CHECK(agent.negotiated_permessage_deflate());

    string binary(70000, '\0');
    binary[0] = static_cast<char>(0xff);
    binary[1] = static_cast<char>(0xfe);
    binary[70000 - 1] = 'z';
    const string messages[] = {"Hello", "", string("a\0b", 3), binary};
    const message_type types[] = {message_type::text, message_type::text, message_type::binary, message_type::binary};
    for (std::size_t index = 0; index < 4; ++index) {
        REQUIRE(agent.send(types[index], messages[index]));
        message reply;
        REQUIRE(agent.receive(reply));
        CHECK(reply.type == types[index]);
        CHECK(reply.data == messages[index]);
    }
    REQUIRE(agent.close());
    CHECK_FALSE(agent.is_open());
    CHECK_FALSE(agent.negotiated_permessage_deflate());
}

TEST_CASE("WebSocket H1 client offers, accepts, and uses permessage-deflate", "[websocket-deflate]") {
    rainy::core::concurrency::atomic<bool> offered{false};
    raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        offered.store(ascii_equal(request.header("Sec-WebSocket-Extensions"), implements::permessage_deflate_response()));
        if (const auto error = write_upgrade(peer, request, implements::permessage_deflate_response())) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::frame incoming;
        if (const auto error = implements::read_frame(channel, pending, incoming, true, false, 65536, true)) {
            return error;
        }
        if (incoming.code != implements::opcode::text || !incoming.compressed) {
            return std::make_error_code(std::errc::protocol_error);
        }
        implements::permessage_deflate_decoder decoder;
        string decoded;
        if (const auto error = decoder.decompress(incoming.payload, decoded, 65536)) {
            return error;
        }
        if (decoded != "client") {
            return std::make_error_code(std::errc::protocol_error);
        }
        implements::permessage_deflate_encoder encoder;
        string compressed;
        if (const auto error = encoder.compress("server", compressed)) {
            return error;
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::text, compressed, false, true)) {
            return error;
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::text, "plain", false)) {
            return error;
        }
        implements::frame closing;
        if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return error;
        }
        if (closing.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        return implements::write_frame(channel, implements::opcode::close, closing.payload, false);
    });

    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    REQUIRE(agent.connect(make_url(fixture.port)));
    REQUIRE(agent.send(message_type::text, "client"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "server");
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "plain");
    REQUIRE(agent.close());
    fixture.join();
    CHECK_FALSE(fixture.error);
    CHECK(offered.load());
}

TEST_CASE("WebSocket H1 client rejects invalid permessage-deflate responses", "[websocket-deflate]") {
    const char *invalid[] = {
        "x-foo",
        " ",
        "permessage-deflate",
        "permessage-deflate; client_no_context_takeover",
        "permessage-deflate; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; unknown",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; server_max_window_bits=10",
        "permessage-deflate; client_no_context_takeover; client_no_context_takeover; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover=1",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover, permessage-deflate; "
        "client_no_context_takeover; server_no_context_takeover",
    };
    for (const auto *value: invalid) {
        raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
            rainy::networking::http::request request;
            if (const auto error = read_request(peer, request)) {
                return error;
            }
            return write_upgrade(peer, request, value);
        });
        client_options options;
        options.enable_permessage_deflate = true;
        options.handshake_timeout = std::chrono::seconds{2};
        client agent(options);
        const auto connected = agent.connect(make_url(fixture.port));
        CHECK_FALSE(connected);
        CHECK(connected.error() == std::errc::protocol_error);
        CHECK(agent.handshake_status() == 101);
        CHECK_FALSE(agent.is_open());
        fixture.join();
        CHECK_FALSE(fixture.error);
    }
}

TEST_CASE("WebSocket H1 server accepts valid permessage-deflate offers and uses compression", "[websocket-deflate]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    rainy::networking::http::http1::connection peer;
    REQUIRE_FALSE(connect_raw(peer, fixture.port, implements::permessage_deflate_response()));
    rainy::networking::http::response response;
    REQUIRE_FALSE(read_response(peer, response));
    CHECK(response.status() == rainy::networking::http::http_code::switching_protocols);
    CHECK(ascii_equal(find_header(response.headers(), "Sec-WebSocket-Extensions"), implements::permessage_deflate_response()));
    auto pending = peer.input.release_buffered();
    implements::h1_transport channel(peer);
    implements::permessage_deflate_encoder encoder;
    string compressed;
    REQUIRE_FALSE(encoder.compress("request", compressed));
    REQUIRE_FALSE(raw_send_frame(channel, implements::opcode::text, compressed, true, true, 0x40));
    implements::frame reply;
    REQUIRE_FALSE(implements::read_frame(channel, pending, reply, false, false, 65536, true));
    CHECK(reply.code == implements::opcode::text);
    CHECK(reply.compressed);
    implements::permessage_deflate_decoder decoder;
    string decoded;
    REQUIRE_FALSE(decoder.decompress(reply.payload, decoded, 65536));
    CHECK(decoded == "request");
    REQUIRE_FALSE(raw_send_frame(channel, implements::opcode::close, close_body(close_code::normal), true, true, 0));
    implements::frame closing;
    REQUIRE_FALSE(implements::read_frame(channel, pending, closing, false, false, 65536, false));
    CHECK(closing.code == implements::opcode::close);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket H1 server declines unsupported permessage-deflate offers", "[websocket-deflate]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    const char *offers[] = {
        "",
        "x-foo",
        "permessage-deflate",
        "permessage-deflate; client_no_context_takeover",
        "permessage-deflate; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; unknown",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; server_max_window_bits=10",
        "permessage-deflate; client_no_context_takeover; client_no_context_takeover; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover=1",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover, permessage-deflate; "
        "client_no_context_takeover; server_no_context_takeover",
    };
    for (const auto *value: offers) {
        rainy::networking::http::http1::connection peer;
        REQUIRE_FALSE(connect_raw(peer, fixture.port, value));
        rainy::networking::http::response response;
        REQUIRE_FALSE(read_response(peer, response));
        CHECK(response.status() == rainy::networking::http::http_code::switching_protocols);
        CHECK(find_header(response.headers(), "Sec-WebSocket-Extensions").empty());
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        REQUIRE_FALSE(raw_send_frame(channel, implements::opcode::text, "plain", true, true, 0));
        implements::frame reply;
        REQUIRE_FALSE(implements::read_frame(channel, pending, reply, false, false, 65536, false));
        CHECK(reply.code == implements::opcode::text);
        CHECK_FALSE(reply.compressed);
        CHECK(reply.payload == "plain");
        REQUIRE_FALSE(raw_send_frame(channel, implements::opcode::close, close_body(close_code::normal), true, true, 0));
        implements::frame closing;
        REQUIRE_FALSE(implements::read_frame(channel, pending, closing, false, false, 65536, false));
        CHECK(closing.code == implements::opcode::close);
    }
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket H1 compressed fragments may interleave Ping", "[websocket-deflate]") {
    rainy::core::concurrency::atomic<bool> pong{false};
    raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        if (const auto error = write_upgrade(peer, request, implements::permessage_deflate_response())) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::permessage_deflate_encoder encoder;
        string compressed;
        if (const auto error = encoder.compress("fragmented compressed message", compressed)) {
            return error;
        }
        const auto split = compressed.size() / 2;
        if (const auto error = raw_send_frame(channel, implements::opcode::text, compressed.substr(0, split), false, false, 0x40)) {
            return error;
        }
        if (const auto error = raw_send_frame(channel, implements::opcode::ping, "probe", false, true, 0)) {
            return error;
        }
        if (const auto error = raw_send_frame(channel, implements::opcode::continuation, compressed.substr(split), false, true, 0)) {
            return error;
        }
        implements::frame reply;
        if (const auto error = implements::read_frame(channel, pending, reply, true, false, 65536, false)) {
            return error;
        }
        pong.store(reply.code == implements::opcode::pong && reply.payload == "probe");
        implements::frame closing;
        if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return error;
        }
        if (closing.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        return implements::write_frame(channel, implements::opcode::close, closing.payload, false);
    });

    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    REQUIRE(agent.connect(make_url(fixture.port)));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "fragmented compressed message");
    REQUIRE(agent.close());
    fixture.join();
    CHECK_FALSE(fixture.error);
    CHECK(pong.load());
}
#endif

#if RAINY_HAS_COMPRESSION
namespace {
    struct scripted_frame {
        implements::opcode code{};
        string payload;
        bool final{true};
        unsigned char rsv{};
    };

    rain_fn client_rejects_frames(const rainy::core::collections::vector<scripted_frame> &frames, const std::errc expected,
                                  const std::uint16_t expected_close, const std::size_t max_message_size, const bool offer_extension)
        -> void {
        rainy::core::concurrency::atomic<unsigned> observed_close{0};
        raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
            rainy::networking::http::request request;
            if (const auto error = read_request(peer, request)) {
                return error;
            }
            const string_view extensions = offer_extension ? implements::permessage_deflate_response() : string_view{};
            if (const auto error = write_upgrade(peer, request, extensions)) {
                return error;
            }
            auto pending = peer.input.release_buffered();
            implements::h1_transport channel(peer);
            for (const auto &frame: frames) {
                if (const auto error = raw_send_frame(channel, frame.code, frame.payload, false, frame.final, frame.rsv)) {
                    return error;
                }
            }
            implements::frame closing;
            if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
                return error;
            }
            if (closing.code != implements::opcode::close) {
                return std::make_error_code(std::errc::protocol_error);
            }
            observed_close.store(implements::read_close_code(closing.payload));
            return std::error_code{};
        });
        client_options options;
        options.enable_permessage_deflate = offer_extension;
        options.max_message_size = max_message_size;
        options.handshake_timeout = std::chrono::seconds{2};
        client agent(options);
        REQUIRE(agent.connect(make_url(fixture.port)));
        message reply;
        CHECK(agent.receive(reply).error() == expected);
        fixture.join();
        CHECK_FALSE(fixture.error);
        CHECK(observed_close.load() == expected_close);
        CHECK_FALSE(agent.is_open());
    }
}

TEST_CASE("WebSocket H1 client rejects invalid compressed frames", "[websocket-deflate]") {
    SECTION("RSV1 on a continuation frame") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::text, "part", false, 0x40});
        frames.push_back({implements::opcode::continuation, "rest", true, 0x40});
        client_rejects_frames(frames, std::errc::protocol_error, 1002, 65536, true);
    }
    SECTION("RSV1 on a control frame") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::ping, "x", true, 0x40});
        client_rejects_frames(frames, std::errc::protocol_error, 1002, 65536, true);
    }
    SECTION("RSV2 or RSV3 on a data frame") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::text, "x", true, 0x20});
        client_rejects_frames(frames, std::errc::protocol_error, 1002, 65536, true);
        rainy::core::collections::vector<scripted_frame> more;
        more.push_back({implements::opcode::text, "x", true, 0x10});
        client_rejects_frames(more, std::errc::protocol_error, 1002, 65536, true);
    }
    SECTION("RSV1 without a negotiated extension") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::text, "x", true, 0x40});
        client_rejects_frames(frames, std::errc::protocol_error, 1002, 65536, false);
    }
    SECTION("An invalid compressed stream") {
        rainy::core::collections::vector<scripted_frame> frames;
        string garbage;
        garbage += static_cast<char>(0xff);
        garbage += static_cast<char>(0xff);
        garbage += static_cast<char>(0xff);
        frames.push_back({implements::opcode::text, garbage, true, 0x40});
        client_rejects_frames(frames, std::errc::protocol_error, 1002, 65536, true);
    }
    SECTION("A truncated compressed stream") {
        rainy::core::collections::vector<scripted_frame> frames;
        string text;
        for (unsigned index = 0; index < 64; ++index) {
            text += "truncated permessage deflate payload phrase ";
        }
        const auto compressed = compressed_of(text);
        frames.push_back({implements::opcode::text, compressed.substr(0, compressed.size() / 2), true, 0x40});
        client_rejects_frames(frames, std::errc::protocol_error, 1002, 65536, true);
    }
    SECTION("An uncompressed fragmented message retains the ordinary limit after negotiation") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::text, "abcd", false, 0});
        frames.push_back({implements::opcode::continuation, "e", true, 0});
        client_rejects_frames(frames, std::errc::message_size, 1009, 4, true);
    }
    SECTION("A compressed message above the decompressed limit") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::text, compressed_of(string(4096, 'z')), true, 0x40});
        client_rejects_frames(frames, std::errc::message_size, 1009, 64, true);
    }
    SECTION("Invalid UTF-8 after decompression") {
        rainy::core::collections::vector<scripted_frame> frames;
        frames.push_back({implements::opcode::text, compressed_of(string("\xc0\x80", 2)), true, 0x40});
        client_rejects_frames(frames, std::errc::illegal_byte_sequence, 1007, 65536, true);
    }
}

TEST_CASE("WebSocket H1 client accepts compressed binary that is not UTF-8", "[websocket-deflate]") {
    raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        if (const auto error = write_upgrade(peer, request, implements::permessage_deflate_response())) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::permessage_deflate_encoder encoder;
        string compressed;
        if (const auto error = encoder.compress(string("\xc0\x80\xff", 3), compressed)) {
            return error;
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::binary, compressed, false, true)) {
            return error;
        }
        implements::frame closing;
        if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return error;
        }
        if (closing.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        return implements::write_frame(channel, implements::opcode::close, closing.payload, false);
    });
    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    REQUIRE(agent.connect(make_url(fixture.port)));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::binary);
    CHECK(reply.data == string("\xc0\x80\xff", 3));
    REQUIRE(agent.close());
    fixture.join();
    CHECK_FALSE(fixture.error);
}
#endif

#if RAINY_HAS_COMPRESSION && RAINY_HAS_OPENSSL
namespace {
    rain_fn make_secure_url(const std::uint16_t port) -> string {
        char digits[5];
        const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
        string output("wss://127.0.0.1:");
        output.append(digits, static_cast<std::size_t>(converted.ptr - digits));
        output += "/";
        return output;
    }

    rain_fn fixture_file(const string_view file) -> string {
        const string_view source = __FILE__;
        string path(source.substr(0, source.find_last_of("/\\") + 1));
        path += "../../http/tests/fixtures/";
        path.append(file.data(), file.size());
        return path;
    }

    class raw_h2_client {
    public:
        explicit raw_h2_client(const std::uint16_t port) {
            using namespace rainy::foundation::io::net::ssl;
            context tls(method::tls_client);
            tls.set_verify_mode(verify_mode::peer);
            tls.set_alpn_protos({"h2"});
            REQUIRE_FALSE(rainy::foundation::io::net::implements::load_tls_trust(tls, fixture_file("localhost-cert.pem")));
            wire.set_deadline(after(std::chrono::seconds{4}));
            REQUIRE_FALSE(wire.connect("127.0.0.1", port));
            REQUIRE_FALSE(wire.handshake(tls, "localhost", true, "h2"));
            REQUIRE(wire.negotiated_protocol() == "h2");
            worker.start([this] { connection.run(wire); });
        }

        ~raw_h2_client() {
            connection.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        rain_fn open(const string_view path, const string_view extensions)
            -> rainy::core::memory::nebula_ptr<rainy::networking::http::http2::stream_channel> {
            rainy::networking::http::request_target target;
            target.scheme("https").host("127.0.0.1").path(path);
            rainy::networking::http::header_fields headers{{"sec-websocket-version", "13"}};
            if (!extensions.empty()) {
                headers.push_back({"sec-websocket-extensions", extensions});
            }
            rainy::networking::http::header_fields fields;
            REQUIRE(rainy::networking::http::http2::encode_connect_fields(target, "websocket", headers, fields));
            return connection.open_connect("websocket", rainy::utility::move(fields), after(std::chrono::seconds{4}), status, error);
        }

        rainy::networking::http::http1::connection wire;
        rainy::networking::http::http2::connection connection{true, 65536, 65536, std::chrono::seconds{4}};
        rainy::foundation::concurrency::thread worker;
        std::uint16_t status{};
        std::error_code error;
    };

    class raw_h2_server {
    public:
        template <typename Fx>
        explicit raw_h2_server(Fx handler) {
            rainy::foundation::io::net::implements::transport_address address;
            REQUIRE_FALSE(listener_.bind({"127.0.0.1", 0}, address));
            port = address.port;
            worker_.start([this, callback = rainy::utility::move(handler)]() mutable {
                using namespace rainy::foundation::io::net::ssl;
                rainy::networking::http::http1::connection wire;
                error = listener_.accept(wire, stop_, after(std::chrono::seconds{4}));
                if (error) {
                    return;
                }
                context tls(method::tls_server);
                error = rainy::foundation::io::net::implements::load_tls_identity(tls, fixture_file("localhost-cert.pem"),
                                                                                  fixture_file("localhost-test-key.pem"), true);
                if (error) {
                    return;
                }
                tls.set_alpn_protos({"h2"});
                wire.set_deadline(after(std::chrono::seconds{4}));
                wire.set_cancel_flag(stop_);
                error = wire.handshake(tls, {}, false, {});
                if (error) {
                    return;
                }
                rainy::networking::http::http2::connection multiplex(false, 65536, 65536, std::chrono::seconds{4}, false, true);
                multiplex.accept_connect([&](rainy::networking::http::http2::stream_channel &stream) {
                    try {
                        callback(stream);
                    } catch (...) {
                        stream.reject(rainy::networking::http::http_code::internal_server_error);
                    }
                });
                const rainy::networking::http::implements::request_dispatch ordinary = [](const rainy::networking::http::request &) {
                    return rainy::networking::http::response{rainy::networking::http::http_code::not_found};
                };
                rainy::core::collections::vector<rainy::foundation::concurrency::thread> dispatchers;
                try {
                    for (std::size_t index = 0; index < 2; ++index) {
                        dispatchers.emplace_back([&] { multiplex.dispatch(ordinary); });
                    }
                } catch (...) {
                    multiplex.stop();
                }
                const rainy::core::concurrency::atomic<bool> no_cancel{false};
                wire.set_cancel_flag(no_cancel);
                const auto run_error = multiplex.run(wire, &stop_, std::chrono::milliseconds{500});
                wire.set_cancel_flag(stop_);
                if (run_error) {
                    wire.interrupt();
                }
                for (auto &dispatcher: dispatchers) {
                    dispatcher.join();
                }
                error = run_error;
            });
        }

        ~raw_h2_server() {
            stop();
        }

        rain_fn stop() -> void {
            stop_.store(true);
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        std::uint16_t port{};
        std::error_code error;

    private:
        rainy::core::concurrency::atomic<bool> stop_{false};
        rainy::foundation::io::net::implements::deadline_listener listener_;
        rainy::foundation::concurrency::thread worker_;
    };
}

TEST_CASE("WebSocket H2 permessage-deflate exchanges compressed messages over verified TLS", "[websocket-deflate]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    config.idle_timeout = std::chrono::seconds{4};
    config.shutdown_timeout = std::chrono::seconds{2};
    config.tls = server_tls_options{fixture_file("localhost-cert.pem"), fixture_file("localhost-test-key.pem")};
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    client_options options;
    options.enable_permessage_deflate = true;
    options.idle_timeout = std::chrono::seconds{4};
    options.handshake_timeout = std::chrono::seconds{4};
    options.tls.ca_file = fixture_file("localhost-cert.pem");
    options.tls.server_name = "localhost";
    client agent(options);
    REQUIRE(agent.connect(make_secure_url(fixture.port)));
    CHECK(agent.negotiated_transport() == transport_policy::http_2);

    string binary(70000, '\0');
    binary[0] = static_cast<char>(0xff);
    binary[69999] = 'z';
    const string messages[] = {"H2 compressed", "", binary};
    const message_type types[] = {message_type::text, message_type::text, message_type::binary};
    for (std::size_t index = 0; index < 3; ++index) {
        REQUIRE(agent.send(types[index], messages[index]));
        message reply;
        REQUIRE(agent.receive(reply));
        CHECK(reply.type == types[index]);
        CHECK(reply.data == messages[index]);
    }
    REQUIRE(agent.close());
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket H2 single-sided permessage-deflate options keep connections working", "[websocket-deflate]") {
    bool client_enabled = true;
    bool server_enabled = false;
    SECTION("Client enabled only") {
    }
    SECTION("Server enabled only") {
        client_enabled = false;
        server_enabled = true;
    }

    auto config = local_server_options();
    config.enable_permessage_deflate = server_enabled;
    config.idle_timeout = std::chrono::seconds{4};
    config.shutdown_timeout = std::chrono::seconds{2};
    config.tls = server_tls_options{fixture_file("localhost-cert.pem"), fixture_file("localhost-test-key.pem")};
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    client_options options;
    options.enable_permessage_deflate = client_enabled;
    options.idle_timeout = std::chrono::seconds{4};
    options.handshake_timeout = std::chrono::seconds{4};
    options.tls.ca_file = fixture_file("localhost-cert.pem");
    options.tls.server_name = "localhost";
    client agent(options);
    REQUIRE(agent.connect(make_secure_url(fixture.port)));
    CHECK(agent.negotiated_transport() == transport_policy::http_2);
    REQUIRE(agent.send(message_type::text, "side"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.data == "side");
    REQUIRE(agent.close());
}

TEST_CASE("WebSocket H2 server accepts valid permessage-deflate offers and declines invalid ones", "[websocket-deflate]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    config.idle_timeout = std::chrono::seconds{4};
    config.shutdown_timeout = std::chrono::seconds{2};
    config.tls = server_tls_options{fixture_file("localhost-cert.pem"), fixture_file("localhost-test-key.pem")};
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    {
        raw_h2_client peer(fixture.port);
        auto stream = peer.open("/ws", implements::permessage_deflate_response());
        REQUIRE(stream);
        CHECK(peer.status == 200);
        CHECK(ascii_equal(find_header(stream->headers(), "sec-websocket-extensions"), implements::permessage_deflate_response()));
        implements::h2_transport channel(*stream);
        channel.set_deadline(after(std::chrono::seconds{4}));
        string pending;
        implements::permessage_deflate_encoder encoder;
        string compressed;
        REQUIRE_FALSE(encoder.compress("h2 request", compressed));
        REQUIRE_FALSE(implements::write_frame(channel, implements::opcode::text, compressed, true, true));
        implements::frame reply;
        REQUIRE_FALSE(implements::read_frame(channel, pending, reply, false, false, 65536, true));
        CHECK(reply.code == implements::opcode::text);
        CHECK(reply.compressed);
        implements::permessage_deflate_decoder decoder;
        string decoded;
        REQUIRE_FALSE(decoder.decompress(reply.payload, decoded, 65536));
        CHECK(decoded == "h2 request");
        REQUIRE_FALSE(raw_send_frame(channel, implements::opcode::close, close_body(close_code::normal), true, true, 0));
        implements::frame closing;
        REQUIRE_FALSE(implements::read_frame(channel, pending, closing, false, false, 65536, false));
        CHECK(closing.code == implements::opcode::close);
    }

    const char *invalid[] = {
        "x-foo",
        "permessage-deflate",
        "permessage-deflate; client_no_context_takeover",
        "permessage-deflate; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; client_max_window_bits=10",
        "permessage-deflate; client_no_context_takeover; client_no_context_takeover; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover, permessage-deflate; "
        "client_no_context_takeover; server_no_context_takeover",
    };
    for (const auto *value: invalid) {
        raw_h2_client peer(fixture.port);
        auto stream = peer.open("/ws", value);
        REQUIRE(stream);
        CHECK(peer.status == 200);
        CHECK(find_header(stream->headers(), "sec-websocket-extensions").empty());
        implements::h2_transport channel(*stream);
        channel.set_deadline(after(std::chrono::seconds{4}));
        string pending;
        REQUIRE_FALSE(implements::write_frame(channel, implements::opcode::text, "plain", true, false));
        implements::frame reply;
        REQUIRE_FALSE(implements::read_frame(channel, pending, reply, false, false, 65536, false));
        CHECK(reply.code == implements::opcode::text);
        CHECK_FALSE(reply.compressed);
        CHECK(reply.payload == "plain");
        REQUIRE_FALSE(raw_send_frame(channel, implements::opcode::close, close_body(close_code::normal), true, true, 0));
        implements::frame closing;
        REQUIRE_FALSE(implements::read_frame(channel, pending, closing, false, false, 65536, false));
        CHECK(closing.code == implements::opcode::close);
    }
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket H2 client offers, accepts, and uses permessage-deflate", "[websocket-deflate]") {
    rainy::core::concurrency::atomic<bool> offered{false};
    raw_h2_server fixture([&](rainy::networking::http::http2::stream_channel &stream) {
        offered.store(
            ascii_equal(find_header(stream.headers(), "sec-websocket-extensions"), implements::permessage_deflate_response()));
        rainy::networking::http::header_fields reply;
        reply.push_back({"sec-websocket-extensions", implements::permessage_deflate_response()});
        if (!stream.accept(rainy::utility::move(reply))) {
            return;
        }
        implements::h2_transport channel(stream);
        channel.set_deadline(after(std::chrono::seconds{4}));
        string pending;
        implements::frame incoming;
        if (implements::read_frame(channel, pending, incoming, true, false, 65536, true)) {
            return;
        }
        if (incoming.code != implements::opcode::text || !incoming.compressed) {
            return;
        }
        implements::permessage_deflate_decoder decoder;
        string decoded;
        if (decoder.decompress(incoming.payload, decoded, 65536) || decoded != "client") {
            return;
        }
        implements::permessage_deflate_encoder encoder;
        string compressed;
        if (encoder.compress("server", compressed)) {
            return;
        }
        if (implements::write_frame(channel, implements::opcode::text, compressed, false, true)) {
            return;
        }
        if (implements::write_frame(channel, implements::opcode::text, "plain", false)) {
            return;
        }
        implements::frame closing;
        if (implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return;
        }
        if (closing.code == implements::opcode::close) {
            static_cast<void>(implements::write_frame(channel, implements::opcode::close, closing.payload, false));
        }
    });

    client_options options;
    options.enable_permessage_deflate = true;
    options.idle_timeout = std::chrono::seconds{4};
    options.handshake_timeout = std::chrono::seconds{4};
    options.tls.ca_file = fixture_file("localhost-cert.pem");
    options.tls.server_name = "localhost";
    client agent(options);
    REQUIRE(agent.connect(make_secure_url(fixture.port)));
    CHECK(agent.negotiated_transport() == transport_policy::http_2);
    REQUIRE(agent.send(message_type::text, "client"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "server");
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "plain");
    REQUIRE(agent.close());
    fixture.stop();
    CHECK(offered.load());
}

TEST_CASE("WebSocket H2 client rejects invalid permessage-deflate responses", "[websocket-deflate]") {
    const char *invalid[] = {
        "x-foo",
        "permessage-deflate",
        "permessage-deflate; client_no_context_takeover",
        "permessage-deflate; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover; server_max_window_bits=10",
        "permessage-deflate; client_no_context_takeover; client_no_context_takeover; server_no_context_takeover",
        "permessage-deflate; client_no_context_takeover; server_no_context_takeover, permessage-deflate; "
        "client_no_context_takeover; server_no_context_takeover",
    };
    for (const auto *value: invalid) {
        raw_h2_server fixture([&](rainy::networking::http::http2::stream_channel &stream) {
            rainy::networking::http::header_fields reply;
            reply.push_back({"sec-websocket-extensions", value});
            static_cast<void>(stream.accept(rainy::utility::move(reply)));
        });
        client_options options;
        options.enable_permessage_deflate = true;
        options.idle_timeout = std::chrono::seconds{4};
        options.handshake_timeout = std::chrono::seconds{4};
        options.tls.ca_file = fixture_file("localhost-cert.pem");
        options.tls.server_name = "localhost";
        client agent(options);
        const auto connected = agent.connect(make_secure_url(fixture.port));
        CHECK_FALSE(connected);
        CHECK(connected.error() == std::errc::protocol_error);
        CHECK(agent.handshake_status() == 200);
        CHECK_FALSE(agent.is_open());
        fixture.stop();
    }
}
#endif
#if RAINY_HAS_COMPRESSION
TEST_CASE("WebSocket client re-negotiates and clears compression state on reconnect", "[websocket-deflate]") {
    raw_h1_server first([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        if (const auto error = write_upgrade(peer, request, implements::permessage_deflate_response())) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::frame incoming;
        if (const auto error = implements::read_frame(channel, pending, incoming, true, false, 65536, true)) {
            return error;
        }
        if (incoming.code != implements::opcode::text || !incoming.compressed) {
            return std::make_error_code(std::errc::protocol_error);
        }
        implements::permessage_deflate_decoder decoder;
        string decoded;
        if (const auto error = decoder.decompress(incoming.payload, decoded, 65536)) {
            return error;
        }
        if (decoded != "first") {
            return std::make_error_code(std::errc::protocol_error);
        }
        implements::permessage_deflate_encoder encoder;
        string compressed;
        if (const auto error = encoder.compress("first reply", compressed)) {
            return error;
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::text, compressed, false, true)) {
            return error;
        }
        implements::frame closing;
        if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return error;
        }
        if (closing.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        return implements::write_frame(channel, implements::opcode::close, closing.payload, false);
    });
    raw_h1_server second([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        if (const auto error = write_upgrade(peer, request, {})) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::frame incoming;
        if (const auto error = implements::read_frame(channel, pending, incoming, true, false, 65536, false)) {
            return error;
        }
        if (incoming.code != implements::opcode::text || incoming.compressed || incoming.payload != "second") {
            return std::make_error_code(std::errc::protocol_error);
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::text, "second reply", false)) {
            return error;
        }
        implements::frame closing;
        if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return error;
        }
        if (closing.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        return implements::write_frame(channel, implements::opcode::close, closing.payload, false);
    });

    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    REQUIRE(agent.connect(make_url(first.port)));
    REQUIRE(agent.send(message_type::text, "first"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "first reply");
    REQUIRE(agent.close());
    first.join();
    CHECK_FALSE(first.error);

    REQUIRE(agent.connect(make_url(second.port)));
    REQUIRE(agent.send(message_type::text, "second"));
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "second reply");
    REQUIRE(agent.close());
    second.join();
    CHECK_FALSE(second.error);
}
#endif

#if RAINY_HAS_COMPRESSION && RAINY_HAS_CXX20
TEST_CASE("WebSocket async permessage-deflate poll path receives compressed messages", "[websocket-deflate][ws-async]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });

    async_options options;
    options.connection.enable_permessage_deflate = true;
    async_client agent(options);
    REQUIRE(agent.async_connect(make_url(fixture.port)).get());
    auto incoming = agent.async_receive();
    REQUIRE(agent.async_send(message_type::text, "poll compressed").get());
    const auto reply = incoming.get();
    REQUIRE(reply);
    CHECK(reply.value.type == message_type::text);
    CHECK(reply.value.data == "poll compressed");
    auto empty = agent.async_receive();
    REQUIRE(agent.async_send(message_type::binary, "").get());
    const auto empty_reply = empty.get();
    REQUIRE(empty_reply);
    CHECK(empty_reply.value.type == message_type::binary);
    CHECK(empty_reply.value.data.empty());
    REQUIRE(agent.async_close().get());
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket async close accepts an in-flight compressed continuation", "[websocket-deflate][ws-async]") {
    rainy::core::concurrency::atomic<bool> pong{false};
    const auto wire = compressed_of("message in flight");
    const auto split = wire.size() / 2;
    raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        if (const auto error = write_upgrade(peer, request, implements::permessage_deflate_response())) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        if (const auto error = raw_send_frame(channel, implements::opcode::text, wire.substr(0, split), false, false, 0x40)) {
            return error;
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::ping, "sync", false)) {
            return error;
        }
        implements::frame frame;
        if (const auto error = implements::read_frame(channel, pending, frame, true, false, 65536)) {
            return error;
        }
        pong.store(frame.code == implements::opcode::pong && frame.payload == "sync");
        if (const auto error = implements::read_frame(channel, pending, frame, true, false, 65536)) {
            return error;
        }
        if (frame.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        if (const auto error = raw_send_frame(channel, implements::opcode::continuation, wire.substr(split), false, true, 0)) {
            return error;
        }
        return implements::write_frame(channel, implements::opcode::close, frame.payload, false);
    });

    async_options options;
    options.connection.enable_permessage_deflate = true;
    async_client agent(options);
    REQUIRE(agent.async_connect(make_url(fixture.port)).get());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!pong.load() && std::chrono::steady_clock::now() < deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE(pong.load());
    CHECK(agent.async_close().get());
    fixture.join();
    CHECK_FALSE(fixture.error);
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket async permessage-deflate reconnects and re-negotiates", "[websocket-deflate][ws-async]") {
    rainy::core::concurrency::atomic<int> connections{0};
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([&](std::error_code error, server::connection &connection) {
        if (!error && ++connections == 1) {
            static_cast<void>(connection.close(close_code::service_restart, "restart"));
        } else if (!error) {
            static_cast<void>(connection.send(message_type::text, "back"));
            echo(error, connection);
        }
    });
    async_options options;
    options.connection.enable_permessage_deflate = true;
    options.reconnect_delay = std::chrono::milliseconds{25};
    options.reconnect_attempts = 2;
    async_client agent(options);
    REQUIRE(agent.async_connect(make_url(fixture.port)).get());
    auto received = agent.async_receive().get();
    REQUIRE(received);
    CHECK(received.value.data == "back");
    auto echoed = agent.async_receive();
    REQUIRE(agent.async_send(message_type::text, "after reconnect").get());
    const auto reply = echoed.get();
    REQUIRE(reply);
    CHECK(reply.value.data == "after reconnect");
    REQUIRE(agent.async_close().get());
    rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{100});
    CHECK(connections.load() == 2);
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket async compression respects receive admission limits", "[websocket-deflate][ws-async]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });
    async_options options;
    options.connection.enable_permessage_deflate = true;
    options.pending_receive_limit = 1;
    async_client agent(options);
    REQUIRE(agent.async_connect(make_url(fixture.port)).get());
    const auto first = agent.async_receive();
    const auto second = agent.async_receive();
    CHECK_FALSE(second.is_pending());
    CHECK(second.get().error == std::errc::resource_unavailable_try_again);
    REQUIRE(agent.async_send(message_type::text, "one").get());
    const auto incoming = first.get();
    REQUIRE(incoming);
    CHECK(incoming.value.data == "one");
    REQUIRE(agent.async_close().get());
}

TEST_CASE("WebSocket async compressed heartbeat clears only with a matching Pong", "[websocket-deflate][ws-async]") {
    raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        if (const auto error = write_upgrade(peer, request, implements::permessage_deflate_response())) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::permessage_deflate_encoder encoder;
        string compressed;
        if (const auto error = encoder.compress("pong ok", compressed)) {
            return error;
        }
        bool sent = false;
        for (;;) {
            implements::frame value;
            if (const auto error = implements::read_frame(channel, pending, value, true, false, 65536, false)) {
                return error;
            }
            if (value.code == implements::opcode::ping) {
                if (const auto error = implements::write_frame(channel, implements::opcode::pong, value.payload, false)) {
                    return error;
                }
                if (!sent) {
                    sent = true;
                    if (const auto error = implements::write_frame(channel, implements::opcode::text, compressed, false, true)) {
                        return error;
                    }
                }
            } else if (value.code == implements::opcode::close) {
                return implements::write_frame(channel, implements::opcode::close, value.payload, false);
            }
        }
    });
    async_options options;
    options.connection.enable_permessage_deflate = true;
    options.heartbeat_interval = std::chrono::milliseconds{20};
    options.pong_timeout = std::chrono::milliseconds{200};
    async_client agent(options);
    REQUIRE(agent.async_connect(make_url(fixture.port)).get());
    const auto incoming = agent.async_receive().get();
    REQUIRE(incoming);
    CHECK(incoming.value.type == message_type::text);
    CHECK(incoming.value.data == "pong ok");
    CHECK(agent.is_open());
    REQUIRE(agent.async_close().get());
    fixture.join();
    CHECK_FALSE(fixture.error);
}
#endif
#if !RAINY_HAS_COMPRESSION
TEST_CASE("WebSocket without optional compression keeps permessage-deflate inert", "[websocket-deflate]") {
    CHECK_FALSE(client_options{}.enable_permessage_deflate);
    CHECK_FALSE(server_options{}.enable_permessage_deflate);
    rainy::networking::http::header_fields fields;
    fields.push_back({"Sec-WebSocket-Extensions", "permessage-deflate; client_no_context_takeover; server_no_context_takeover"});
    bool accepted = true;
    CHECK_FALSE(implements::client_accepts_permessage_deflate(fields, true, accepted));
    CHECK_FALSE(accepted);
    CHECK_FALSE(implements::server_accepts_permessage_deflate(fields, true));
    client_options optioned;
    optioned.enable_permessage_deflate = true;
    rainy::networking::http::header_fields offered;
    implements::append_permessage_deflate_offer(optioned, offered);
    CHECK(offered.empty());

    rainy::core::concurrency::atomic<bool> offered_on_wire{false};
    raw_h1_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        if (const auto error = read_request(peer, request)) {
            return error;
        }
        offered_on_wire.store(!request.header("Sec-WebSocket-Extensions").empty());
        if (const auto error = write_upgrade(peer, request, {})) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::h1_transport channel(peer);
        implements::frame incoming;
        if (const auto error = implements::read_frame(channel, pending, incoming, true, false, 65536, false)) {
            return error;
        }
        if (incoming.code != implements::opcode::text || incoming.compressed || incoming.payload != "plain") {
            return std::make_error_code(std::errc::protocol_error);
        }
        if (const auto error = implements::write_frame(channel, implements::opcode::text, "plain", false)) {
            return error;
        }
        implements::frame closing;
        if (const auto error = implements::read_frame(channel, pending, closing, true, false, 65536, false)) {
            return error;
        }
        if (closing.code != implements::opcode::close) {
            return std::make_error_code(std::errc::protocol_error);
        }
        return implements::write_frame(channel, implements::opcode::close, closing.payload, false);
    });
    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    const auto connected = agent.connect(make_url(fixture.port));
    CAPTURE(connected.error().message());
    REQUIRE(connected);
    CHECK_FALSE(agent.negotiated_permessage_deflate());
    REQUIRE(agent.send(message_type::text, "plain"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "plain");
    REQUIRE(agent.close());
    fixture.join();
    CHECK_FALSE(fixture.error);
    CHECK_FALSE(offered_on_wire.load());
}

TEST_CASE("WebSocket without optional compression keeps real endpoints working", "[websocket-deflate]") {
    auto config = local_server_options();
    config.enable_permessage_deflate = true;
    running_server fixture(config);
    fixture.start([](std::error_code error, server::connection &connection) { echo(error, connection); });
    client_options options;
    options.enable_permessage_deflate = true;
    client agent(options);
    REQUIRE(agent.connect(make_url(fixture.port)));
    CHECK_FALSE(agent.negotiated_permessage_deflate());
    REQUIRE(agent.send(message_type::text, "plain"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "plain");
    REQUIRE(agent.close());
    CHECK_FALSE(agent.is_open());
}
#endif
