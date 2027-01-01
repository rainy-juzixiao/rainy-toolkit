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
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/implements/http2/frame.hpp>
#include <rainy/networking/http/implements/http2/hpack_encoder.hpp>
#include <rainy/networking/http/server.hpp>
#include <stdexcept>

namespace {
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::foundation::io::net::implements::deadline_stream;

    class loopback_server {
    public:
        explicit loopback_server(rainy::networking::http::server_options options) : server(rainy::utility::move(options)) {
        }

        ~loopback_server() {
            stop();
        }

        rain_fn start() -> void {
            REQUIRE_FALSE(server.bind({"127.0.0.1", 0}));
            port = server.local_address().port;
            REQUIRE(port != 0);
            worker.start([this] { error = server.serve(); });
        }

        rain_fn stop() -> void {
            server.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        rain_fn settled_streams() const -> rainy::networking::http::http2_statistics {
            // Peer receipt can precede local write completion. Keep the connection open while checking the final totals.
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{2};
            auto value = server.http2_snapshot();
            while (value.active_streams && std::chrono::steady_clock::now() < limit) {
                rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
                value = server.http2_snapshot();
            }
            REQUIRE(value.active_streams == 0);
            return value;
        }

        rain_fn url(rainy::core::text::string_view scheme = "http") const -> string {
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            string value{scheme};
            value += "://127.0.0.1:";
            value.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return value;
        }

        rainy::networking::http::server server;
        std::error_code error;
        std::uint16_t port{};
        rainy::foundation::concurrency::thread worker;
    };

    rain_fn url_for(const std::uint16_t port) -> string {
        char digits[5];
        const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
        string value{"http://127.0.0.1:"};
        value.append(digits, static_cast<std::size_t>(converted.ptr - digits));
        return value;
    }

    rain_fn send_raw(deadline_stream &socket, const string_view bytes) -> void {
        std::error_code error;
        REQUIRE(rainy::foundation::io::write(socket, rainy::foundation::io::const_buffer{bytes.data(), bytes.size()}, error) ==
                bytes.size());
        REQUIRE_FALSE(error);
    }

    rain_fn read_raw(deadline_stream &socket, const std::size_t length) -> string {
        string bytes(length, '\0');
        std::error_code error;
        std::size_t read{};
        while (read < length) {
            const auto count = socket.read_some(rainy::foundation::io::mutable_buffer{bytes.data() + read, length - read}, error);
            REQUIRE_FALSE(error);
            REQUIRE(count != 0);
            read += count;
        }
        return bytes;
    }

    rain_fn read_peer_frame(deadline_stream &socket) -> rainy::networking::http::http2::frame {
        rainy::networking::http::http2::frame packet;
        REQUIRE(rainy::networking::http::http2::decode_frame_header(read_raw(socket, 9), packet.header));
        packet.payload = read_raw(socket, packet.header.length);
        return packet;
    }

    rain_fn setting_value(const string_view payload, const std::uint16_t id, std::uint32_t &value) -> bool {
        using namespace rainy::networking::http::http2;
        for (std::size_t offset = 0; offset + 6 <= payload.size(); offset += 6) {
            const auto found = (static_cast<unsigned>(static_cast<unsigned char>(payload[offset])) << 8) |
                               static_cast<unsigned char>(payload[offset + 1]);
            if (found == id) {
                value = read_uint32(payload.substr(offset + 2, 4));
                return true;
            }
        }
        return false;
    }

    rain_fn append_setting(string &payload, const std::uint16_t id, const std::uint32_t value) -> void {
        payload += static_cast<char>((id >> 8) & 0xff);
        payload += static_cast<char>(id & 0xff);
        rainy::networking::http::http2::append_uint32(payload, value);
    }

    rain_fn request_block() -> string {
        return string{"\x82\x86\x84\x01\x09localhost", 14};
    }

    rain_fn slow_block() -> string {
        return string{"\x82\x86\x04\x05/slow\x01\x09localhost", 20};
    }

    rain_fn connect_raw(deadline_stream &wire, const std::uint16_t port) -> void {
        wire.set_deadline(rainy::foundation::io::net::implements::after(std::chrono::seconds{5}));
        REQUIRE_FALSE(wire.connect("127.0.0.1", port));
    }

    rain_fn expect_client_rejects_setting(const std::uint16_t id, const std::uint32_t value,
                                          const rainy::networking::http::http2::error_code expected) -> void {
        using namespace rainy::networking::http;
        using namespace rainy::networking::http::http2;
        CAPTURE(id, value);
        rainy::foundation::io::net::implements::deadline_listener listener;
        rainy::foundation::io::net::implements::transport_address address;
        REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
        client_options config;
        config.protocol = protocol_policy::http_2_only;
        config.timeout = std::chrono::seconds{4};
        client agent(url_for(address.port), config);
        result reply{std::make_error_code(std::errc::operation_in_progress)};
        rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join,
                                                      [&] { reply = agent.get("/"); });
        deadline_stream peer;
        const rainy::core::concurrency::atomic<bool> stop{false};
        const auto deadline = rainy::foundation::io::net::implements::after(std::chrono::seconds{5});
        REQUIRE_FALSE(listener.accept(peer, stop, deadline));
        peer.set_deadline(deadline);
        REQUIRE(read_raw(peer, sizeof(connection_preface) - 1) == connection_preface);
        REQUIRE(read_peer_frame(peer).header.type == frame_type::settings);
        string payload;
        append_setting(payload, id, value);
        send_raw(peer, encode_frame(frame_type::settings, 0, 0, payload));
        const auto close = read_peer_frame(peer);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(expected));
        worker.join();
        CHECK_FALSE(reply);
    }
}

TEST_CASE("HTTP/2 options keep existing SETTINGS defaults and reject invalid ranges") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    const http2_options defaults{};
    CHECK(defaults.max_concurrent_streams == 100);
    CHECK(defaults.initial_window_size == 65535);
    CHECK(defaults.header_table_size == 4096);
    CHECK(defaults.max_frame_size == 16384);

    rainy::foundation::io::net::implements::deadline_listener listener;
    rainy::foundation::io::net::implements::transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    client_options client_config;
    client_config.protocol = protocol_policy::http_2_only;
    client_config.http2.max_frame_size = 16383;
    {
        client rejected(url_for(address.port), client_config);
        CHECK(rejected.get("/").error() == std::errc::invalid_argument);
        CHECK(rejected.http2_snapshot().active_connections == 0);
    }
    client_config.http2 = defaults;
    client_config.http2.max_frame_size = 16777216;
    {
        client rejected(url_for(address.port), client_config);
        CHECK(rejected.get("/").error() == std::errc::invalid_argument);
    }
    client_config.http2 = defaults;
    client_config.http2.initial_window_size = 0x80000000u;
    {
        client rejected(url_for(address.port), client_config);
        CHECK(rejected.get("/").error() == std::errc::invalid_argument);
    }
    client_config.http2.initial_window_size = 0xffffffffu;
    {
        client rejected(url_for(address.port), client_config);
        CHECK(rejected.get("/").error() == std::errc::invalid_argument);
    }

    server_options server_config;
    server_config.protocol = protocol_policy::http_2_only;
    {
        server_config.http2.max_frame_size = 16383;
        server rejected(server_config);
        CHECK(rejected.bind({"127.0.0.1", 0}) == std::errc::invalid_argument);
    }
    server_config.http2 = defaults;
    {
        server_config.http2.max_frame_size = 16777216;
        server rejected(server_config);
        CHECK(rejected.bind({"127.0.0.1", 0}) == std::errc::invalid_argument);
    }
    server_config.http2 = defaults;
    {
        server_config.http2.initial_window_size = 0x80000000u;
        server rejected(server_config);
        CHECK(rejected.bind({"127.0.0.1", 0}) == std::errc::invalid_argument);
    }
    server_config.http2 = defaults;
    {
        server_config.http2.initial_window_size = 0xffffffffu;
        server rejected(server_config);
        CHECK(rejected.bind({"127.0.0.1", 0}) == std::errc::invalid_argument);
    }
    server_config.http2 = defaults;
    server_config.http2.max_concurrent_streams = 0;
    server_config.http2.initial_window_size = 0x7fffffffu;
    server_config.http2.header_table_size = 0;
    server_config.http2.max_frame_size = 16777215;
    {
        server accepted(server_config);
        CHECK_FALSE(accepted.bind({"127.0.0.1", 0}));
        accepted.stop();
    }

    http2_options invalid = defaults;
    invalid.max_frame_size = 100;
    REQUIRE_THROWS_AS(connection(true, 65536, 65536, std::chrono::seconds{1}, false, false, 0, invalid), std::invalid_argument);
}

TEST_CASE("HTTP/2 advertises configured SETTINGS and accepts the negotiated header table size") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_concurrent_streams = 7;
    config.http2.initial_window_size = 20000;
    config.http2.header_table_size = 0;
    config.http2.max_frame_size = 32768;
    loopback_server fixture(config);
    fixture.server.get("/", [](const request &) { return response{}.body("ok"); });
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    string client_settings;
    append_setting(client_settings, 0x03, 3);
    append_setting(client_settings, 0x04, 1024);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, client_settings));
    const auto greeting = read_peer_frame(wire);
    REQUIRE(greeting.header.type == frame_type::settings);
    std::uint32_t value{};
    REQUIRE(setting_value(greeting.payload, 0x01, value));
    CHECK(value == 0);
    REQUIRE(setting_value(greeting.payload, 0x03, value));
    CHECK(value == 7);
    REQUIRE(setting_value(greeting.payload, 0x04, value));
    CHECK(value == 20000);
    REQUIRE(setting_value(greeting.payload, 0x05, value));
    CHECK(value == 32768);
    REQUIRE(setting_value(greeting.payload, 0x06, value));
    CHECK(value == config.max_request_header_size);

    const auto acknowledged = read_peer_frame(wire);
    REQUIRE(acknowledged.header.type == frame_type::settings);
    REQUIRE((acknowledged.header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));

    string block;
    block += static_cast<char>(0x20);
    block += request_block();
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 1, block));
    const auto headers = read_peer_frame(wire);
    REQUIRE(headers.header.type == frame_type::headers);
    CHECK(headers.header.stream_id == 1);
    CHECK((headers.header.flags & end_headers) != 0);
    const auto data = read_peer_frame(wire);
    REQUIRE(data.header.type == frame_type::data);
    CHECK(data.header.stream_id == 1);
    CHECK(data.payload == "ok");
    CHECK((data.header.flags & end_stream) != 0);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 rejects a header block that ignores the advertised HPACK table size") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.header_table_size = 0;
    loopback_server fixture(config);
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    const auto acknowledged = read_peer_frame(wire);
    REQUIRE((acknowledged.header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 1, request_block()));
    const auto close = read_peer_frame(wire);
    REQUIRE(close.header.type == frame_type::goaway);
    CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::compression_error));
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 rejects frames larger than the configured maximum frame size") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_frame_size = 32768;
    loopback_server fixture(config);
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    const string oversized(32769, 'x');
    send_raw(wire, encode_frame(frame_type::data, 0, 1, oversized));
    const auto close = read_peer_frame(wire);
    REQUIRE(close.header.type == frame_type::goaway);
    CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::frame_size_error));
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 server validates peer SETTINGS and acknowledgements") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    loopback_server fixture(config);
    fixture.start();

    struct bad_setting {
        std::uint16_t id;
        std::uint32_t value;
        error_code expected;
    };
    const bad_setting cases[] = {{0x02, 2, error_code::protocol_error},
                                 {0x04, 0x80000000u, error_code::flow_control_error},
                                 {0x05, 16383, error_code::protocol_error},
                                 {0x05, 16777216, error_code::protocol_error},
                                 {0x08, 2, error_code::protocol_error}};
    for (const auto &item: cases) {
        CAPTURE(item.id, item.value);
        deadline_stream wire;
        connect_raw(wire, fixture.port);
        send_raw(wire, connection_preface);
        string payload;
        append_setting(payload, item.id, item.value);
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, payload));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(item.expected));
    }
    {
        deadline_stream wire;
        connect_raw(wire, fixture.port);
        send_raw(wire, connection_preface);
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, string{"12345", 5}));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::frame_size_error));
    }
    {
        deadline_stream wire;
        connect_raw(wire, fixture.port);
        send_raw(wire, connection_preface);
        send_raw(wire, encode_frame(frame_type::settings, ack, 0, string{"1", 1}));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::frame_size_error));
    }
    {
        deadline_stream wire;
        connect_raw(wire, fixture.port);
        send_raw(wire, connection_preface);
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
        send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
        send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::protocol_error));
    }
    {
        deadline_stream wire;
        connect_raw(wire, fixture.port);
        send_raw(wire, connection_preface);
        string payload;
        append_setting(payload, 0x02, 0);
        append_setting(payload, 0x99, 5);
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, payload));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        const auto acknowledged = read_peer_frame(wire);
        REQUIRE(acknowledged.header.type == frame_type::settings);
        CHECK((acknowledged.header.flags & ack) != 0);
    }
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 client validates peer SETTINGS") {
    expect_client_rejects_setting(0x02, 1, rainy::networking::http::http2::error_code::protocol_error);
    expect_client_rejects_setting(0x04, 0x80000000u, rainy::networking::http::http2::error_code::flow_control_error);
    expect_client_rejects_setting(0x05, 16383, rainy::networking::http::http2::error_code::protocol_error);
    expect_client_rejects_setting(0x05, 16777216, rainy::networking::http::http2::error_code::protocol_error);
    expect_client_rejects_setting(0x08, 2, rainy::networking::http::http2::error_code::protocol_error);
}

TEST_CASE("HTTP/2 client accepts ENABLE_PUSH zero and advertises configured SETTINGS") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    rainy::foundation::io::net::implements::deadline_listener listener;
    rainy::foundation::io::net::implements::transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    client_options config;
    config.protocol = protocol_policy::http_2_only;
    config.timeout = std::chrono::seconds{4};
    config.http2.max_concurrent_streams = 5;
    config.http2.initial_window_size = 8192;
    config.http2.header_table_size = 2048;
    config.http2.max_frame_size = 20000;
    client agent(url_for(address.port), config);
    result reply{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join,
                                                  [&] { reply = agent.get("/"); });
    deadline_stream peer;
    const rainy::core::concurrency::atomic<bool> stop{false};
    const auto deadline = rainy::foundation::io::net::implements::after(std::chrono::seconds{5});
    REQUIRE_FALSE(listener.accept(peer, stop, deadline));
    peer.set_deadline(deadline);
    REQUIRE(read_raw(peer, sizeof(connection_preface) - 1) == connection_preface);
    const auto client_settings = read_peer_frame(peer);
    REQUIRE(client_settings.header.type == frame_type::settings);
    std::uint32_t value{};
    REQUIRE(setting_value(client_settings.payload, 0x02, value));
    CHECK(value == 0);
    REQUIRE(setting_value(client_settings.payload, 0x01, value));
    CHECK(value == 2048);
    REQUIRE(setting_value(client_settings.payload, 0x03, value));
    CHECK(value == 5);
    REQUIRE(setting_value(client_settings.payload, 0x04, value));
    CHECK(value == 8192);
    REQUIRE(setting_value(client_settings.payload, 0x05, value));
    CHECK(value == 20000);
    REQUIRE(setting_value(client_settings.payload, 0x06, value));
    CHECK(value == 65536);

    string server_settings;
    append_setting(server_settings, 0x02, 0);
    append_setting(server_settings, 0x01, 4096);
    append_setting(server_settings, 0x03, 8);
    append_setting(server_settings, 0x04, 1024);
    append_setting(server_settings, 0x05, 16384);
    append_setting(server_settings, 0x99, 7);
    send_raw(peer, encode_frame(frame_type::settings, 0, 0, server_settings));
    send_raw(peer, encode_frame(frame_type::settings, ack, 0, {}));
    bool acked = false;
    rainy::networking::http::http2::frame headers;
    while (!acked || headers.header.type != frame_type::headers) {
        auto packet = read_peer_frame(peer);
        if (packet.header.type == frame_type::settings) {
            REQUIRE((packet.header.flags & ack) != 0);
            acked = true;
        } else if (packet.header.type == frame_type::headers) {
            headers = rainy::utility::move(packet);
        }
    }
    CHECK(headers.header.stream_id == 1);
    string response_block;
    rainy::networking::http::http2::hpack_encode_integer(response_block, 2048, 5, 0x20);
    response_block += "\x88";
    send_raw(peer, encode_frame(frame_type::headers, end_headers | end_stream, 1, response_block));
    worker.join();
    CAPTURE(reply.error().value(), reply.error().message());
    REQUIRE(reply);
    CHECK(reply->version() == http_version::http_2);
    CHECK(agent.http2_snapshot().active_connections == 1);
    CHECK(agent.http2_snapshot().completed_streams == 1);
    CHECK(agent.http2_snapshot().failed_streams == 0);
}

TEST_CASE("HTTP/2 recovers a negative configured flow-control window through WINDOW_UPDATE") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    rainy::foundation::io::net::implements::deadline_listener listener;
    rainy::foundation::io::net::implements::transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    client_options config;
    config.protocol = protocol_policy::http_2_only;
    config.timeout = std::chrono::seconds{5};
    client agent(url_for(address.port), config);
    result reply{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join,
                                                  [&] { reply = agent.post("/upload", "0123456789"); });
    deadline_stream peer;
    const rainy::core::concurrency::atomic<bool> stop{false};
    const auto deadline = rainy::foundation::io::net::implements::after(std::chrono::seconds{5});
    REQUIRE_FALSE(listener.accept(peer, stop, deadline));
    peer.set_deadline(deadline);
    REQUIRE(read_raw(peer, sizeof(connection_preface) - 1) == connection_preface);
    REQUIRE(read_peer_frame(peer).header.type == frame_type::settings);

    string settings;
    append_setting(settings, 0x04, 5);
    append_setting(settings, 0x05, 16384);
    send_raw(peer, encode_frame(frame_type::settings, 0, 0, settings));
    send_raw(peer, encode_frame(frame_type::settings, ack, 0, {}));
    bool acked = false;
    bool headers_seen = false;
    bool first_data = false;
    string first_payload;
    while (!acked || !headers_seen || !first_data) {
        const auto packet = read_peer_frame(peer);
        if (packet.header.type == frame_type::settings) {
            REQUIRE((packet.header.flags & ack) != 0);
            acked = true;
        } else if (packet.header.type == frame_type::headers) {
            headers_seen = true;
            CHECK(packet.header.stream_id == 1);
        } else if (packet.header.type == frame_type::data) {
            first_data = true;
            first_payload = packet.payload;
            CHECK(packet.header.stream_id == 1);
            CHECK((packet.header.flags & end_stream) == 0);
        }
    }
    CHECK(first_payload == "01234");

    const auto drain_until_pong = [&](const string_view expected) {
        for (;;) {
            const auto packet = read_peer_frame(peer);
            if (packet.header.type == frame_type::data) {
                return false;
            }
            if (packet.header.type == frame_type::ping && (packet.header.flags & ack) != 0) {
                CHECK(string_view{packet.payload} == expected);
                return true;
            }
        }
    };

    string zero;
    append_setting(zero, 0x04, 0);
    send_raw(peer, encode_frame(frame_type::settings, 0, 0, zero));
    send_raw(peer, encode_frame(frame_type::ping, 0, 0, "negative"));
    CHECK(drain_until_pong("negative"));

    string update;
    append_uint32(update, 4);
    send_raw(peer, encode_frame(frame_type::window_update, 0, 1, update));
    send_raw(peer, encode_frame(frame_type::ping, 0, 0, "zerotwoo"));
    CHECK(drain_until_pong("zerotwoo"));

    update.clear();
    append_uint32(update, 1);
    send_raw(peer, encode_frame(frame_type::window_update, 0, 1, update));
    send_raw(peer, encode_frame(frame_type::ping, 0, 0, "oneoneon"));
    CHECK(drain_until_pong("oneoneon"));

    update.clear();
    append_uint32(update, 1);
    send_raw(peer, encode_frame(frame_type::window_update, 0, 1, update));
    const auto next = read_peer_frame(peer);
    if (next.header.type == frame_type::goaway) {
        CAPTURE(read_uint32(string_view{next.payload}.substr(4)));
    }
    REQUIRE(next.header.type == frame_type::data);
    CHECK(next.header.stream_id == 1);
    CHECK(next.payload == "5");
    CHECK((next.header.flags & end_stream) == 0);

    update.clear();
    append_uint32(update, 4);
    send_raw(peer, encode_frame(frame_type::window_update, 0, 1, update));
    const auto last = read_peer_frame(peer);
    REQUIRE(last.header.type == frame_type::data);
    CHECK(last.header.stream_id == 1);
    CHECK(last.payload == "6789");
    CHECK((last.header.flags & end_stream) != 0);

    send_raw(peer, encode_frame(frame_type::headers, end_headers | end_stream, 1, string{"\x88", 1}));
    worker.join();
    REQUIRE(reply);
    CHECK(reply->version() == http_version::http_2);
    CHECK(agent.http2_snapshot().active_streams == 0);
    CHECK(agent.http2_snapshot().completed_streams == 1);
    CHECK(agent.http2_snapshot().failed_streams == 0);
}

TEST_CASE("HTTP/2 small configured windows still make upload and download progress") {
    using namespace rainy::networking::http;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.initial_window_size = 4;
    loopback_server fixture(config);
    fixture.server.post("/echo", [](const request &message) { return response{}.body(message.body()); });
    fixture.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{5};
    options.http2.initial_window_size = 4;
    client agent(fixture.url(), options);
    const string body = "0123456789";
    const auto reply = agent.post("/echo", body);
    REQUIRE(reply);
    CHECK(reply->version() == http_version::http_2);
    CHECK(reply->body() == body);
    CHECK(agent.http2_snapshot().active_streams == 0);
    CHECK(agent.http2_snapshot().completed_streams == 1);
    CHECK(agent.http2_snapshot().failed_streams == 0);
    const auto settled = fixture.settled_streams();
    CHECK(settled.completed_streams == 1);
    CHECK(settled.failed_streams == 0);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 honours the peer stream limit without cancelling active requests") {
    using namespace rainy::networking::http;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_concurrent_streams = 1;
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool first_entered = false;
    bool second_entered = false;
    bool release = false;
    rainy::core::concurrency::atomic<unsigned> active{0};
    rainy::core::concurrency::atomic<unsigned> peak{0};
    loopback_server fixture(config);
    fixture.server.get("/first", [&](const request &) {
        const auto now = active.fetch_add(1) + 1;
        auto previous = peak.load();
        while (now > previous && !peak.compare_exchange_weak(previous, now)) {
        }
        rainy::foundation::concurrency::unique_lock lock(mutex);
        first_entered = true;
        changed.notify_all();
        changed.wait_for(lock, std::chrono::seconds{3}, [&] { return release; });
        active.fetch_sub(1);
        return response{}.body("first");
    });
    fixture.server.get("/second", [&](const request &) {
        const auto now = active.fetch_add(1) + 1;
        auto previous = peak.load();
        while (now > previous && !peak.compare_exchange_weak(previous, now)) {
        }
        {
            rainy::foundation::concurrency::unique_lock lock(mutex);
            second_entered = true;
            changed.notify_all();
        }
        active.fetch_sub(1);
        return response{}.body("second");
    });
    fixture.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{5};
    client agent(fixture.url(), options);
    result first{std::make_error_code(std::errc::operation_in_progress)};
    result second{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread one(rainy::foundation::concurrency::thread::policy::auto_join,
                                               [&] { first = agent.get("/first"); });
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds{3}, [&] { return first_entered; }));
    }
    CHECK(fixture.server.http2_snapshot().active_streams == 1);
    CHECK(agent.http2_snapshot().active_streams == 1);
    CHECK(agent.http2_snapshot().completed_streams == 0);
    rainy::foundation::concurrency::thread two(rainy::foundation::concurrency::thread::policy::auto_join,
                                               [&] { second = agent.get("/second"); });
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        CHECK_FALSE(changed.wait_for(lock, std::chrono::milliseconds{150}, [&] { return second_entered; }));
        release = true;
    }
    changed.notify_all();
    one.join();
    two.join();
    REQUIRE(first);
    CHECK(first->version() == http_version::http_2);
    CHECK(first->body() == "first");
    REQUIRE(second);
    CHECK(second->version() == http_version::http_2);
    CHECK(second->body() == "second");
    CHECK(peak.load() == 1);
    CHECK(agent.http2_snapshot().active_streams == 0);
    CHECK(agent.http2_snapshot().completed_streams == 2);
    CHECK(agent.http2_snapshot().failed_streams == 0);
    const auto settled = fixture.settled_streams();
    CHECK(settled.completed_streams == 2);
    CHECK(settled.failed_streams == 0);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 server refuses streams above its configured limit and keeps existing streams") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_concurrent_streams = 1;
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    unsigned entered = 0;
    bool release = false;
    loopback_server fixture(config);
    fixture.server.get("/slow", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        ++entered;
        changed.notify_all();
        changed.wait_for(lock, std::chrono::seconds{3}, [&] { return release; });
        return response{}.body("slow");
    });
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 1, slow_block()));
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds{3}, [&] { return entered == 1; }));
    }
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 3, slow_block()));
    const auto refused = read_peer_frame(wire);
    REQUIRE(refused.header.type == frame_type::rst_stream);
    CHECK(refused.header.stream_id == 3);
    CHECK(read_uint32(refused.payload) == static_cast<std::uint32_t>(error_code::refused_stream));
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
    }
    changed.notify_all();
    bool response_headers = false;
    bool end = false;
    string response_data;
    while (!end) {
        const auto packet = read_peer_frame(wire);
        if (packet.header.type == frame_type::headers && packet.header.stream_id == 1) {
            response_headers = true;
        } else if (packet.header.type == frame_type::data && packet.header.stream_id == 1) {
            response_data += packet.payload;
            end = (packet.header.flags & end_stream) != 0;
        }
    }
    CHECK(response_headers);
    CHECK(response_data == "slow");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        CHECK(entered == 1);
    }
    const auto settled = fixture.settled_streams();
    CHECK(settled.completed_streams == 1);
    CHECK(settled.failed_streams == 0);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 rejects zero WINDOW_UPDATE increments and stream window overflow") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    unsigned entered = 0;
    bool release = false;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_concurrent_streams = 4;
    loopback_server fixture(config);
    fixture.server.get("/slow", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        ++entered;
        changed.notify_all();
        changed.wait_for(lock, std::chrono::seconds{3}, [&] { return release; });
        return response{}.body("slow");
    });
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 1, slow_block()));
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 3, slow_block()));
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        REQUIRE(changed.wait_for(lock, std::chrono::seconds{3}, [&] { return entered == 2; }));
    }
    string increment;
    append_uint32(increment, max_stream_id);
    send_raw(wire, encode_frame(frame_type::window_update, 0, 1, increment));
    const auto overflow = read_peer_frame(wire);
    REQUIRE(overflow.header.type == frame_type::rst_stream);
    CHECK(overflow.header.stream_id == 1);
    CHECK(read_uint32(overflow.payload) == static_cast<std::uint32_t>(error_code::flow_control_error));

    string zero;
    append_uint32(zero, 0);
    send_raw(wire, encode_frame(frame_type::window_update, 0, 3, zero));
    const auto invalid = read_peer_frame(wire);
    REQUIRE(invalid.header.type == frame_type::rst_stream);
    CHECK(invalid.header.stream_id == 3);
    CHECK(read_uint32(invalid.payload) == static_cast<std::uint32_t>(error_code::protocol_error));

    {
        deadline_stream second;
        connect_raw(second, fixture.port);
        send_raw(second, connection_preface);
        send_raw(second, encode_frame(frame_type::settings, 0, 0, {}));
        REQUIRE(read_peer_frame(second).header.type == frame_type::settings);
        REQUIRE((read_peer_frame(second).header.flags & ack) != 0);
        send_raw(second, encode_frame(frame_type::settings, ack, 0, {}));
        send_raw(second, encode_frame(frame_type::window_update, 0, 0, zero));
        const auto close = read_peer_frame(second);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::protocol_error));
    }
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
    }
    changed.notify_all();
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 statistics count successes and failures once and fall back to idle") {
    using namespace rainy::networking::http;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.max_request_body_size = 8;
    loopback_server fixture(config);
    fixture.server.get("/ok", [](const request &) { return response{}.body("hello"); });
    fixture.server.post("/echo", [](const request &) { return response{}.body("ignored"); });
    fixture.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{5};
    client agent(fixture.url(), options);
    const auto initial_client = agent.http2_snapshot();
    const auto initial_server = fixture.server.http2_snapshot();
    CHECK(initial_client.active_connections == 0);
    CHECK(initial_client.active_streams == 0);
    CHECK(initial_client.completed_streams == 0);
    CHECK(initial_client.failed_streams == 0);
    CHECK(initial_client.bytes_sent == 0);
    CHECK(initial_client.bytes_received == 0);
    CHECK(initial_server.active_connections == 0);
    CHECK(initial_server.active_streams == 0);
    CHECK(initial_server.completed_streams == 0);
    CHECK(initial_server.failed_streams == 0);
    CHECK(initial_server.bytes_sent == 0);
    CHECK(initial_server.bytes_received == 0);

    const auto ok = agent.get("/ok");
    REQUIRE(ok);
    CHECK(ok->version() == http_version::http_2);
    CHECK(ok->body() == "hello");
    auto client_stats = agent.http2_snapshot();
    auto server_stats = fixture.settled_streams();
    CHECK(client_stats.active_connections == 1);
    CHECK(client_stats.active_streams == 0);
    CHECK(client_stats.completed_streams == 1);
    CHECK(client_stats.failed_streams == 0);
    CHECK(client_stats.bytes_sent > 0);
    CHECK(client_stats.bytes_received > 0);
    CHECK(server_stats.active_connections == 1);
    CHECK(server_stats.active_streams == 0);
    CHECK(server_stats.completed_streams == 1);
    CHECK(server_stats.failed_streams == 0);
    CHECK(server_stats.bytes_sent > 0);
    CHECK(server_stats.bytes_received > 0);

    const auto failed = agent.post("/echo", "0123456789abcdef");
    CHECK(failed.error() == std::errc::connection_reset);
    client_stats = agent.http2_snapshot();
    server_stats = fixture.settled_streams();
    CHECK(client_stats.active_streams == 0);
    CHECK(client_stats.completed_streams == 1);
    CHECK(client_stats.failed_streams == 1);
    CHECK(server_stats.active_streams == 0);
    CHECK(server_stats.completed_streams == 1);
    CHECK(server_stats.failed_streams == 1);

    const auto again = agent.get("/ok");
    REQUIRE(again);
    CHECK(again->body() == "hello");
    client_stats = agent.http2_snapshot();
    server_stats = fixture.settled_streams();
    CHECK(client_stats.completed_streams == 2);
    CHECK(client_stats.failed_streams == 1);
    CHECK(server_stats.completed_streams == 2);
    CHECK(server_stats.failed_streams == 1);
    const auto transferred = client_stats.bytes_sent + client_stats.bytes_received;
    const auto next = agent.get("/ok");
    REQUIRE(next);
    const auto later = agent.http2_snapshot();
    CHECK(later.completed_streams == 3);
    CHECK(later.failed_streams == 1);
    CHECK(later.bytes_sent + later.bytes_received > transferred);
    CHECK(later.active_streams == 0);
    CHECK(later.active_connections == 1);

    agent.close_idle_connections();
    CHECK(agent.http2_snapshot().active_connections == 0);
    CHECK(agent.http2_snapshot().active_streams == 0);
    CHECK(agent.http2_snapshot().completed_streams == 3);
    CHECK(agent.http2_snapshot().failed_streams == 1);
    fixture.stop();
    CHECK(fixture.server.http2_snapshot().active_connections == 0);
    CHECK(fixture.server.http2_snapshot().active_streams == 0);
    CHECK(fixture.server.http2_snapshot().completed_streams == 3);
    CHECK(fixture.server.http2_snapshot().failed_streams == 1);
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 tuned options keep automatic HTTP/1.1 and HTTP/2 serving compatible") {
    using namespace rainy::networking::http;
    server_options config;
    config.protocol = protocol_policy::automatic;
    config.http2.max_concurrent_streams = 4;
    config.http2.initial_window_size = 2048;
    config.http2.header_table_size = 2048;
    config.http2.max_frame_size = 20000;
    loopback_server fixture(config);
    fixture.server.post("/echo", [](const request &message) { return response{}.body(message.body() + "\n"); });
    fixture.start();

    client_options options;
    options.timeout = std::chrono::seconds{3};
    client http1(fixture.url(), options);
    const auto legacy = http1.post("/echo", "hello");
    REQUIRE(legacy);
    CHECK(legacy->version() == http_version::http_1_1);
    CHECK(legacy->body() == "hello\n");
    CHECK(http1.http2_snapshot().active_connections == 0);
    CHECK(http1.http2_snapshot().completed_streams == 0);

    options.protocol = protocol_policy::http_2_only;
    client http2(fixture.url(), options);
    const auto multiplexed = http2.post("/echo", "hello");
    REQUIRE(multiplexed);
    CHECK(multiplexed->version() == http_version::http_2);
    CHECK(multiplexed->body() == "hello\n");
    CHECK(http2.http2_snapshot().completed_streams == 1);
    CHECK(http2.http2_snapshot().failed_streams == 0);
    const auto settled = fixture.settled_streams();
    CHECK(settled.completed_streams == 1);
    CHECK(settled.failed_streams == 0);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 distinguishes failed streams from requests waiting for an identifier", "[h2-review]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    rainy::foundation::io::net::implements::deadline_listener listener;
    rainy::foundation::io::net::implements::transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    client_options config;
    config.protocol = protocol_policy::http_2_only;
    config.timeout = std::chrono::seconds{4};
    bool waiting = false;
    bool malformed = false;
    bool streaming = false;
    bool reset = false;
    SECTION("GOAWAY while waiting for peer capacity") {
        waiting = true;
    }
    SECTION("GOAWAY after opening a stream") {
    }
    SECTION("peer resets a stream") {
        reset = true;
    }
    SECTION("short buffered response") {
        malformed = true;
    }
    SECTION("short streamed response") {
        malformed = true;
        streaming = true;
    }

    client agent(url_for(address.port), config);
    result reply{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        if (streaming) {
            request_target target;
            target.path("/");
            reply = agent.send(request{"GET", target}, [](string_view) -> std::error_code { return {}; });
        } else {
            reply = agent.get("/");
        }
    });
    deadline_stream peer;
    const rainy::core::concurrency::atomic<bool> stop{false};
    const auto deadline = rainy::foundation::io::net::implements::after(std::chrono::seconds{5});
    REQUIRE_FALSE(listener.accept(peer, stop, deadline));
    peer.set_deadline(deadline);
    REQUIRE(read_raw(peer, sizeof(connection_preface) - 1) == connection_preface);
    const auto settings = read_peer_frame(peer);
    REQUIRE(settings.header.type == frame_type::settings);
    std::uint32_t value{};
    CHECK_FALSE(setting_value(settings.payload, 1, value));
    CHECK_FALSE(setting_value(settings.payload, 4, value));
    CHECK_FALSE(setting_value(settings.payload, 5, value));
    REQUIRE(setting_value(settings.payload, 3, value));
    CHECK(value == 100);
    REQUIRE(setting_value(settings.payload, 2, value));
    CHECK(value == 0);

    string limits;
    append_setting(limits, 3, waiting ? 0 : 1);
    send_raw(peer, encode_frame(frame_type::settings, 0, 0, limits));
    send_raw(peer, encode_frame(frame_type::settings, ack, 0, {}));
    REQUIRE((read_peer_frame(peer).header.flags & ack) != 0);
    if (!waiting) {
        const auto headers = read_peer_frame(peer);
        REQUIRE(headers.header.type == frame_type::headers);
        REQUIRE(headers.header.stream_id == 1);
    }
    const auto live = agent.http2_snapshot();
    CHECK(live.active_connections == 1);
    CHECK(live.active_streams == (waiting ? 0 : 1));
    CHECK(live.completed_streams + live.failed_streams == 0);

    if (malformed) {
        hpack_encoder encoder;
        send_raw(peer, encode_frame(frame_type::headers, end_headers | end_stream, 1,
                                    encoder.encode({{":status", "200"}, {"content-length", "1"}})));
        const auto rejected = read_peer_frame(peer);
        REQUIRE(rejected.header.type == frame_type::rst_stream);
        CHECK(read_uint32(rejected.payload) == static_cast<std::uint32_t>(error_code::protocol_error));
    } else if (reset) {
        send_raw(peer, encode_frame(frame_type::rst_stream, 0, 1, string(4, '\0')));
    } else {
        send_raw(peer, encode_frame(frame_type::goaway, 0, 0, string(8, '\0')));
    }
    worker.join();
    CHECK_FALSE(reply);
    if (malformed) {
        CHECK(reply.error() == std::errc::protocol_error);
    }
    agent.close_idle_connections();
    const auto final = agent.http2_snapshot();
    CHECK(final.active_connections == 0);
    CHECK(final.active_streams == 0);
    CHECK(final.completed_streams == 0);
    CHECK(final.failed_streams == (waiting ? 0 : 1));
}

TEST_CASE("HTTP/2 automatic detection counts the entire preface once and isolates servers", "[h2-review]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::automatic;
    loopback_server first(config);
    loopback_server second(config);
    first.start();
    second.start();

    deadline_stream wire;
    connect_raw(wire, first.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    const auto greeting = read_peer_frame(wire);
    REQUIRE(greeting.header.type == frame_type::settings);
    std::uint32_t value{};
    CHECK_FALSE(setting_value(greeting.payload, 1, value));
    CHECK_FALSE(setting_value(greeting.payload, 2, value));
    CHECK_FALSE(setting_value(greeting.payload, 4, value));
    CHECK_FALSE(setting_value(greeting.payload, 5, value));
    REQUIRE(setting_value(greeting.payload, 3, value));
    CHECK(value == 100);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(frame_type::ping, 0, 0, "12345678"));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::ping);
    const auto live = first.server.http2_snapshot();
    CHECK(live.active_connections == 1);
    CHECK(live.bytes_received == 24 + 9 + 9 + 17);
    CHECK(second.server.http2_snapshot().bytes_received == 0);
    CHECK(second.server.http2_snapshot().active_connections == 0);

    first.stop();
    const auto closing = read_peer_frame(wire);
    REQUIRE(closing.header.type == frame_type::goaway);
    const auto final = first.server.http2_snapshot();
    CHECK(final.active_connections == 0);
    CHECK(final.bytes_sent == 9 + greeting.payload.size() + 9 + 17 + 9 + closing.payload.size());
    CHECK(final.bytes_received == live.bytes_received);
    second.stop();
    CHECK_FALSE(first.error);
    CHECK_FALSE(second.error);
}

TEST_CASE("HTTP/2 receive limits apply after the initial SETTINGS acknowledgement", "[h2-review]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.header_table_size = 0;
    config.http2.initial_window_size = 2;
    loopback_server fixture(config);
    fixture.server.get("/", [](const request &message) { return response{}.body(message.body()); });
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::headers, end_headers, 1, request_block()));
    send_raw(wire, encode_frame(frame_type::data, end_stream, 1, "early"));
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    const auto credit = read_peer_frame(wire);
    REQUIRE(credit.header.type == frame_type::window_update);
    CHECK(credit.header.stream_id == 0);
    REQUIRE(read_peer_frame(wire).header.type == frame_type::headers);
    const auto echoed = read_peer_frame(wire);
    REQUIRE(echoed.header.type == frame_type::data);
    CHECK(echoed.payload == "early");

    string block{"\x20", 1};
    block += request_block();
    send_raw(wire, encode_frame(frame_type::headers, end_headers, 3, block));
    send_raw(wire, encode_frame(frame_type::data, end_stream, 3, "bad"));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::window_update);
    const auto rejected = read_peer_frame(wire);
    REQUIRE(rejected.header.type == frame_type::rst_stream);
    CHECK(read_uint32(rejected.payload) == static_cast<std::uint32_t>(error_code::flow_control_error));
    fixture.stop();
    const auto final = fixture.server.http2_snapshot();
    CHECK(final.active_streams == 0);
    CHECK(final.completed_streams == 1);
    CHECK(final.failed_streams == 1);
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 client stream limit is directional and large frames round trip", "[h2-review]") {
    using namespace rainy::networking::http;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_frame_size = 32768;
    loopback_server fixture(config);
    fixture.server.post("/", [](const request &message) { return response{}.body(message.body()); });
    fixture.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{3};
    options.http2.max_concurrent_streams = 0;
    options.http2.max_frame_size = 32768;
    client first(fixture.url(), options);
    client second(fixture.url(), options);
    const string body(32768, 'q');
    const auto reply = first.post("/", body);
    REQUIRE(reply);
    CHECK(reply->body() == body);
    CHECK(first.http2_snapshot().completed_streams == 1);
    CHECK(second.http2_snapshot().completed_streams == 0);
    CHECK(second.http2_snapshot().bytes_sent == 0);
    REQUIRE(second.post("/", "second"));
    CHECK(fixture.server.http2_snapshot().active_connections == 2);
    first.close_idle_connections();
    CHECK(first.http2_snapshot().active_connections == 0);
    CHECK(second.http2_snapshot().active_connections == 1);
    CHECK(second.http2_snapshot().completed_streams == 1);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 zero initial windows grant stream credit only after valid headers", "[h2-review]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.initial_window_size = 0;
    loopback_server fixture(config);
    fixture.server.post("/", [](const request &message) { return response{}.body(message.body()); });
    fixture.server.get("/", [](const request &message) { return response{}.body(message.body()); });
    fixture.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{5};
    options.http2.initial_window_size = 0;
    client agent(fixture.url(), options);
    const string body(65537, 'z');
    const auto result = agent.post("/", body);
    REQUIRE(result);
    CHECK(result->body() == body);
    CHECK(agent.http2_snapshot().completed_streams == 1);
    agent.close_idle_connections();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    const auto greeting = read_peer_frame(wire);
    std::uint32_t value{};
    REQUIRE(setting_value(greeting.payload, 4, value));
    CHECK(value == 0);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(frame_type::headers, end_headers, 1, request_block()));
    const auto credit = read_peer_frame(wire);
    REQUIRE(credit.header.type == frame_type::window_update);
    CHECK(credit.header.stream_id == 1);
    CHECK(read_uint32(credit.payload) == default_frame_size);
    send_raw(wire, encode_frame(frame_type::rst_stream, 0, 1, string(4, '\0')));
    send_raw(wire, encode_frame(frame_type::ping, 0, 0, "finished"));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::ping);
    fixture.stop();
    const auto final = fixture.server.http2_snapshot();
    CHECK(final.active_connections == 0);
    CHECK(final.active_streams == 0);
    CHECK(final.completed_streams == 1);
    CHECK(final.failed_streams == 1);
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 window overflow terminates the connection and releases open streams", "[h2-review]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    loopback_server fixture(config);
    fixture.server.get("/", [](const request &message) { return response{}.body(message.body()); });
    fixture.start();
    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(frame_type::headers, end_headers, 1, request_block()));
    string increment;
    SECTION("connection WINDOW_UPDATE") {
        append_uint32(increment, max_stream_id);
        send_raw(wire, encode_frame(frame_type::window_update, 0, 0, increment));
    }
    SECTION("positive SETTINGS delta on an existing stream") {
        append_uint32(increment, 1);
        send_raw(wire, encode_frame(frame_type::window_update, 0, 1, increment));
        string settings;
        append_setting(settings, 4, max_stream_id);
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, settings));
    }
    const auto close = read_peer_frame(wire);
    REQUIRE(close.header.type == frame_type::goaway);
    CHECK(read_uint32(string_view{close.payload}.substr(4)) == static_cast<std::uint32_t>(error_code::flow_control_error));
    fixture.stop();
    const auto final = fixture.server.http2_snapshot();
    CHECK(final.active_connections == 0);
    CHECK(final.active_streams == 0);
    CHECK(final.completed_streams == 0);
    CHECK(final.failed_streams == 1);
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 negotiated frame size preserves the independent connection window", "[h2-review]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.http2.max_frame_size = 32768;
    loopback_server fixture(config);
    fixture.server.post("/", [](const request &message) { return response{}.body(message.body() + message.body()); });
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    string limits;
    append_setting(limits, 4, 131072);
    append_setting(limits, 5, 32768);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, limits));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    auto block = request_block();
    block[0] = static_cast<char>(0x83); // Indexed :method POST.
    send_raw(wire, encode_frame(frame_type::headers, end_headers, 1, block));
    const string body(32768, 'x');
    send_raw(wire, encode_frame(frame_type::data, end_stream, 1, body));
    const auto credit = read_peer_frame(wire);
    REQUIRE(credit.header.type == frame_type::window_update);
    CHECK(credit.header.stream_id == 0);
    CHECK(read_uint32(credit.payload) == body.size());
    REQUIRE(read_peer_frame(wire).header.type == frame_type::headers);

    const auto first = read_peer_frame(wire);
    REQUIRE(first.header.type == frame_type::data);
    CHECK(first.payload == body);
    const auto second = read_peer_frame(wire);
    REQUIRE(second.header.type == frame_type::data);
    CHECK(second.payload.size() == 32767);
    CHECK((second.header.flags & end_stream) == 0);
    send_raw(wire, encode_frame(frame_type::ping, 0, 0, "nocredit"));
    const auto pong = read_peer_frame(wire);
    REQUIRE(pong.header.type == frame_type::ping);
    CHECK((pong.header.flags & ack) != 0);
    CHECK(fixture.server.http2_snapshot().active_streams == 1);

    string increment;
    append_uint32(increment, 1);
    send_raw(wire, encode_frame(frame_type::window_update, 0, 0, increment));
    const auto last = read_peer_frame(wire);
    REQUIRE(last.header.type == frame_type::data);
    CHECK(last.payload == "x");
    CHECK((last.header.flags & end_stream) != 0);
    fixture.stop();
    const auto final = fixture.server.http2_snapshot();
    CHECK(final.active_streams == 0);
    CHECK(final.completed_streams == 1);
    CHECK(final.failed_streams == 0);
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 expires a stalled response with CANCEL and keeps the connection usable", "[h2-review][stream-deadline]") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    config.request_timeout = std::chrono::milliseconds{500};
    loopback_server fixture(config);
    fixture.server.get("/", [](const request &) { return response{}.body("held"); });
    fixture.start();

    deadline_stream wire;
    connect_raw(wire, fixture.port);
    send_raw(wire, connection_preface);
    string settings;
    append_setting(settings, 4, 0);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, settings));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
    REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));

    // With no stream credit the server may send HEADERS but must not send DATA.
    send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, 1, request_block()));
    REQUIRE(read_peer_frame(wire).header.type == frame_type::headers);
    const auto reset = read_peer_frame(wire);
    REQUIRE(reset.header.type == frame_type::rst_stream);
    REQUIRE(reset.header.stream_id == 1);
    REQUIRE(reset.payload.size() == 4);
    CHECK(read_uint32(reset.payload) == static_cast<std::uint32_t>(error_code::cancel));

    send_raw(wire, encode_frame(frame_type::ping, 0, 0, "deadline"));
    const auto pong = read_peer_frame(wire);
    REQUIRE(pong.header.type == frame_type::ping);
    CHECK((pong.header.flags & ack) != 0);
    CHECK(pong.payload == "deadline");
    const auto counts = fixture.settled_streams();
    CHECK(counts.failed_streams == 1);
    CHECK(counts.completed_streams == 0);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}
