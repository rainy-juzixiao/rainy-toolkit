/*
 * Copyright 2026 rainy-juzixiao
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
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/http2/frame.hpp>
#include <rainy/networking/http/server.hpp>

namespace {
    class loopback_server {
    public:
        explicit loopback_server(rainy::networking::http::server_options options) : server(rainy::utility::move(options)) {
        }

        ~loopback_server() {
            stop();
        }

        void start() {
            REQUIRE_FALSE(server.bind({"127.0.0.1", 0}));
            port = server.local_address().port;
            REQUIRE(port != 0);
            thread_.start([this] { error = server.serve(); });
        }

        void stop() {
            server.stop();
            if (thread_.joinable()) {
                thread_.join();
            }
        }

        rainy::core::text::string url(rainy::core::text::string_view scheme = "http") const {
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            rainy::core::text::string value{scheme};
            value += "://127.0.0.1:";
            value.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return value;
        }

        rainy::networking::http::server server;
        std::error_code error;
        std::uint16_t port{};

    private:
        rainy::foundation::concurrency::thread thread_;
    };

    void send_raw(rainy::foundation::io::net::implements::deadline_stream &socket, rainy::core::text::string_view bytes) {
        std::error_code error;
        REQUIRE(rainy::foundation::io::write(socket, rainy::foundation::io::const_buffer{bytes.data(), bytes.size()}, error) ==
                bytes.size());
        REQUIRE_FALSE(error);
    }

    rainy::core::text::string read_raw(rainy::foundation::io::net::implements::deadline_stream &socket, std::size_t length) {
        rainy::core::text::string bytes(length, '\0');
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

    rainy::networking::http::http2::frame read_peer_frame(rainy::foundation::io::net::implements::deadline_stream &socket) {
        rainy::networking::http::http2::frame packet;
        REQUIRE(rainy::networking::http::http2::decode_frame_header(read_raw(socket, 9), packet.header));
        packet.payload = read_raw(socket, packet.header.length);
        return packet;
    }
}

TEST_CASE("HTTP/2 prior knowledge multiplexes requests and replenishes body windows") {
    using namespace rainy::networking::http;
    server_options server_config;
    server_config.protocol = protocol_policy::http_2_only;
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool first_arrived = false;
    bool second_done = false;
    loopback_server fixture(server_config);
    fixture.server.get("/first", [&](const request &message) {
        if (message.version() != http_version::http_2) {
            return response{http_code::bad_request};
        }
        rainy::foundation::concurrency::unique_lock lock(mutex);
        first_arrived = true;
        changed.notify_all();
        if (!changed.wait_for(lock, std::chrono::seconds{3}, [&] { return second_done; })) {
            return response{http_code::internal_server_error};
        }
        return response{}.body("first");
    });
    fixture.server.get("/other/{id}", [](const request &message) { return response{}.body(message.path_param("id")); });
    fixture.server.post("/echo", [](const request &message) { return response{}.body(message.body()); });
    fixture.start();

    client_options client_config;
    client_config.protocol = protocol_policy::http_2_only;
    client_config.timeout = std::chrono::seconds{4};
    client agent(fixture.url(), client_config);
    result first{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread first_thread(rainy::foundation::concurrency::thread::policy::auto_join,
                                                        [&] { first = agent.get("/first"); });
    bool entered{};
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        entered = changed.wait_for(lock, std::chrono::seconds{3}, [&] { return first_arrived; });
    }
    const auto second = agent.get("/other/second");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        second_done = true;
    }
    changed.notify_all();
    first_thread.join();
    CHECK(entered);
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->body() == "first");
    CHECK(second->body() == "second");
    CHECK(second->version() == http_version::http_2);

    rainy::core::collections::vector<rainy::foundation::concurrency::thread> threads;
    threads.reserve(10);
    rainy::core::concurrency::atomic<unsigned> successes{0};
    for (unsigned i = 0; i != 10; ++i) {
        threads.emplace_back(rainy::foundation::concurrency::thread::policy::auto_join, [&, i] {
            auto path = rainy::core::text::string{"/other/"};
            path += static_cast<char>('0' + i);
            const auto reply = agent.get(path);
            if (reply && reply->body().size() == 1 && reply->body().front() == static_cast<char>('0' + i)) {
                successes.fetch_add(1);
            }
        });
    }
    for (auto &thread: threads) {
        thread.join();
    }
    CHECK(successes.load() == 10);

    const rainy::core::text::string large(1024 * 1024, 'h');
    const auto echoed = agent.post("/echo", large);
    CAPTURE(echoed.error().value(), echoed.error().message());
    REQUIRE(echoed);
    CHECK(echoed->body() == large);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("HTTP/2 accepts unknown frames and rejects a broken continuation sequence") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options options;
    options.protocol = protocol_policy::http_2_only;
    loopback_server fixture(options);
    fixture.start();

    rainy::foundation::io::net::implements::deadline_stream wire;
    wire.set_deadline(rainy::foundation::io::net::implements::after(std::chrono::seconds{3}));
    REQUIRE_FALSE(wire.connect("127.0.0.1", fixture.port));
    send_raw(wire, connection_preface);
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    CHECK(read_peer_frame(wire).header.type == frame_type::settings);
    const auto acknowledged = read_peer_frame(wire);
    CHECK(acknowledged.header.type == frame_type::settings);
    CHECK((acknowledged.header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
    send_raw(wire, encode_frame(static_cast<frame_type>(0xa0), 0xff, 0, "ignored"));
    send_raw(wire, encode_frame(frame_type::ping, 0, 0, "12345678"));
    const auto pong = read_peer_frame(wire);
    CHECK(pong.header.type == frame_type::ping);
    CHECK(pong.payload == "12345678");

    send_raw(wire, encode_frame(frame_type::headers, 0, 1, {}));
    send_raw(wire, encode_frame(frame_type::ping, 0, 0, "12345678"));
    const auto close = read_peer_frame(wire);
    CHECK(close.header.type == frame_type::goaway);
    REQUIRE(close.payload.size() >= 8);
    CHECK(read_uint32(rainy::core::text::string_view{close.payload}.substr(4)) ==
          static_cast<std::uint32_t>(error_code::protocol_error));
}

#if RAINY_HAS_OPENSSL
TEST_CASE("HTTP/2 negotiates TLS and automatic falls back to HTTP/1.1") {
    using namespace rainy::networking::http;
    const rainy::core::text::string_view file = __FILE__;
    const auto directory = file.substr(0, file.find_last_of("/\\") + 1);
    const auto root = rainy::core::text::string{directory} + "fixtures/";
    for (const auto policy: {protocol_policy::automatic, protocol_policy::http_1_1_only}) {
        server_options server_config;
        server_config.protocol = policy;
        server_tls_options tls;
        tls.certificate_chain_file = root + "localhost-cert.pem";
        tls.private_key_file = root + "localhost-test-key.pem";
        server_config.tls = rainy::utility::move(tls);
        loopback_server fixture(server_config);
        fixture.server.get("/", [](const request &) { return response{}.body("negotiated"); });
        fixture.start();

        client_options config;
        config.timeout = std::chrono::seconds{3};
        config.tls.ca_file = root + "localhost-cert.pem";
        config.tls.server_name = "localhost";
        client automatic(fixture.url("https"), config);
        const auto answer = automatic.get("/");
        REQUIRE(answer);
        CHECK(answer->body() == "negotiated");
        CHECK(answer->version() == (policy == protocol_policy::automatic ? http_version::http_2 : http_version::http_1_1));
        config.protocol = protocol_policy::http_2_only;
        client forced(fixture.url("https"), config);
        const auto explicit_version = forced.get("/");
        if (policy == protocol_policy::http_1_1_only) {
            CHECK(explicit_version.error() == std::errc::protocol_not_supported);
        } else {
            REQUIRE(explicit_version);
            CHECK(explicit_version->version() == http_version::http_2);
        }
    }
}
#endif

TEST_CASE("HTTP/2 waits for peer stream credit and queues streams on the same connection") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    rainy::foundation::io::net::implements::deadline_listener listener;
    rainy::foundation::io::net::implements::transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    char digits[5];
    const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), address.port);
    rainy::core::text::string url = "http://127.0.0.1:";
    url.append(digits, static_cast<std::size_t>(converted.ptr - digits));

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{5};
    client agent(url, options);
    result one{std::make_error_code(std::errc::operation_in_progress)};
    result two{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread first(rainy::foundation::concurrency::thread::policy::auto_join,
                                                 [&] { one = agent.post("/put", "0123456789"); });

    rainy::foundation::io::net::implements::deadline_stream peer;
    const rainy::core::concurrency::atomic<bool> stop{false};
    const auto deadline = rainy::foundation::io::net::implements::after(std::chrono::seconds{4});
    REQUIRE_FALSE(listener.accept(peer, stop, deadline));
    peer.set_deadline(deadline);
    REQUIRE(read_raw(peer, sizeof(connection_preface) - 1) == connection_preface);
    REQUIRE(read_peer_frame(peer).header.type == frame_type::settings);
    rainy::core::text::string settings{"\x00\x03", 2};
    append_uint32(settings, 1);
    settings.append("\x00\x04", 2);
    append_uint32(settings, 5);
    send_raw(peer, encode_frame(frame_type::settings, 0, 0, settings));
    send_raw(peer, encode_frame(frame_type::settings, ack, 0, {}));
    REQUIRE(read_peer_frame(peer).header.type == frame_type::settings);
    auto headers = read_peer_frame(peer);
    REQUIRE(headers.header.type == frame_type::headers);
    const auto id = headers.header.stream_id;
    CHECK(id == 1);
    auto data = read_peer_frame(peer);
    REQUIRE(data.header.type == frame_type::data);
    CHECK(data.header.stream_id == id);
    CHECK(data.payload == "01234");

    rainy::foundation::concurrency::thread second(rainy::foundation::concurrency::thread::policy::auto_join,
                                                  [&] { two = agent.get("/next"); });
    rainy::core::text::string update;
    append_uint32(update, 5);
    send_raw(peer, encode_frame(frame_type::window_update, 0, id, update));
    data = read_peer_frame(peer);
    REQUIRE(data.header.type == frame_type::data);
    CHECK(data.header.stream_id == id);
    CHECK(data.payload == "56789");
    CHECK((data.header.flags & end_stream) != 0);
    const rainy::core::text::string_view ok{"\x88", 1};
    send_raw(peer, encode_frame(frame_type::headers, end_headers | end_stream, id, ok));

    headers = read_peer_frame(peer);
    REQUIRE(headers.header.type == frame_type::headers);
    CHECK(headers.header.stream_id == 3);
    send_raw(peer, encode_frame(frame_type::headers, end_headers | end_stream, headers.header.stream_id, ok));
    first.join();
    second.join();
    REQUIRE(one);
    REQUIRE(two);
    CHECK(one->version() == http_version::http_2);
    CHECK(two->version() == http_version::http_2);
}

TEST_CASE("HTTP/2 separates stream header errors from connection errors") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;
    server_options options;
    options.protocol = protocol_policy::http_2_only;
    loopback_server fixture(options);
    fixture.start();

    rainy::foundation::io::net::implements::deadline_stream wire;
    wire.set_deadline(rainy::foundation::io::net::implements::after(std::chrono::seconds{4}));
    REQUIRE_FALSE(wire.connect("127.0.0.1", fixture.port));
    send_raw(wire, connection_preface);

    SECTION("the first frame must be SETTINGS") {
        send_raw(wire, encode_frame(frame_type::ping, 0, 0, "12345678"));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(rainy::core::text::string_view{close.payload}.substr(4)) ==
              static_cast<std::uint32_t>(error_code::protocol_error));
    }

    SECTION("extended CONNECT setting rejects values other than zero and one") {
        rainy::core::text::string settings;
        settings += static_cast<char>(0);
        settings += static_cast<char>(settings_enable_connect_protocol);
        append_uint32(settings, 2);
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, settings));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(rainy::core::text::string_view{close.payload}.substr(4)) ==
              static_cast<std::uint32_t>(error_code::protocol_error));
    }

    SECTION("malformed headers reset streams and connection window overflow closes the connection") {
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
        send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
        const rainy::core::text::string valid{"\x82\x86\x84\x01\x09"
                                              "localhost",
                                              14};
        const rainy::core::text::string malformed[] = {valid + rainy::core::text::string{"\x00\x01"
                                                                                         "X"
                                                                                         "\x01"
                                                                                         "v",
                                                                                         5},
                                                       valid + rainy::core::text::string{"\x00\x02"
                                                                                         ":x"
                                                                                         "\x01"
                                                                                         "v",
                                                                                         6},
                                                       valid + rainy::core::text::string{"\x00\x0a"
                                                                                         "connection"
                                                                                         "\x05"
                                                                                         "close",
                                                                                         18},
                                                       rainy::core::text::string{"\x82\x86\x01\x09"
                                                                                 "localhost",
                                                                                 13},
                                                       valid + rainy::core::text::string{"\x00\x01"
                                                                                         "x"
                                                                                         "\x01"
                                                                                         "v"
                                                                                         "\x84",
                                                                                         6},
                                                       rainy::core::text::string{"\x00\x09:protocol\x09websocket", 21} + valid};
        std::uint32_t id = 1;
        for (const auto &block: malformed) {
            send_raw(wire, encode_frame(frame_type::headers, end_headers | end_stream, id, block));
            const auto reset = read_peer_frame(wire);
            REQUIRE(reset.header.type == frame_type::rst_stream);
            CHECK(reset.header.stream_id == id);
            CHECK(read_uint32(reset.payload) == static_cast<std::uint32_t>(error_code::protocol_error));
            id += 2;
        }
        rainy::core::text::string overflow;
        append_uint32(overflow, max_stream_id);
        send_raw(wire, encode_frame(frame_type::window_update, 0, 0, overflow));
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(rainy::core::text::string_view{close.payload}.substr(4)) ==
              static_cast<std::uint32_t>(error_code::flow_control_error));
    }

    SECTION("server stop sends GOAWAY") {
        send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
        REQUIRE(read_peer_frame(wire).header.type == frame_type::settings);
        REQUIRE((read_peer_frame(wire).header.flags & ack) != 0);
        send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
        fixture.server.stop();
        const auto close = read_peer_frame(wire);
        REQUIRE(close.header.type == frame_type::goaway);
        CHECK(read_uint32(rainy::core::text::string_view{close.payload}.substr(4)) ==
              static_cast<std::uint32_t>(error_code::no_error));
    }
}

TEST_CASE("HTTP/2 body limits reset individual streams without closing the connection") {
    using namespace rainy::networking::http;
    server_options server_limits;
    server_limits.protocol = protocol_policy::http_2_only;
    server_limits.max_request_body_size = 24;
    loopback_server fixture(server_limits);
    fixture.server.get("/small", [](const request &) { return response{}.body("yes"); });
    fixture.server.get("/large", [](const request &) { return response{}.body("123456789012345678901234567890"); });
    fixture.server.post("/small", [](const request &) { return response{}.body("post"); });
    fixture.start();
    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{3};
    options.max_response_body_size = 24;
    client agent(fixture.url(), options);
    CHECK(agent.get("/large").error() == std::errc::message_size);
    const auto oversized = agent.post("/small", "123456789012345678901234567890");
    CHECK(oversized.error() == std::errc::connection_reset);
    const auto reply = agent.get("/small");
    REQUIRE(reply);
    CHECK(reply->body() == "yes");
}

TEST_CASE("HTTP/2 applies header limits and cancels expired requests independently") {
    using namespace rainy::networking::http;
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool release = false;
    server_options limits;
    limits.protocol = protocol_policy::http_2_only;
    limits.max_request_header_size = 512;
    loopback_server fixture(limits);
    fixture.server.get("/late", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        changed.wait_for(lock, std::chrono::seconds{2}, [&] { return release; });
        return response{}.body("expired");
    });
    fixture.server.get("/ok", [](const request &) { return response{}.body("ok"); });
    fixture.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::milliseconds{300};
    client agent(fixture.url(), options);
    const auto huge = agent.get("/ok", {{"x-large", rainy::core::text::string(1024, 'a')}});
    CHECK(huge.error() == std::errc::message_size);
    const auto expired = agent.get("/late");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
    }
    changed.notify_all();
    CHECK(expired.error() == std::errc::timed_out);
    const auto reply = agent.get("/ok");
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
}

TEST_CASE("HTTP automatic serves cleartext HTTP/1.1 and HTTP/2 prior knowledge on one port") {
    using namespace rainy::networking::http;

    loopback_server fixture(server_options{});
    fixture.server.post("/echo", [](const request &message) { return response{}.body(message.body() + "\n"); });
    fixture.start();

    const auto url = fixture.url();
    client_options options;
    options.timeout = std::chrono::seconds{2};
    client http1(url, options);
    const auto legacy = http1.post("/echo", "hello");
    REQUIRE(legacy);
    CHECK(legacy->version() == http_version::http_1_1);
    CHECK(legacy->body() == "hello\n");

    options.protocol = protocol_policy::http_2_only;
    client http2(url, options);
    const auto multiplexed = http2.post("/echo", "hello", "application/x-www-form-urlencoded", {{"Content-Length", "5"}});
    REQUIRE(multiplexed);
    CHECK(multiplexed->version() == http_version::http_2);
    CHECK(multiplexed->body() == "hello\n");

    const auto reused = http1.post("/echo", "again");
    REQUIRE(reused);
    CHECK(reused->version() == http_version::http_1_1);
    CHECK(reused->body() == "again\n");
}

TEST_CASE("HTTP automatic detects a cleartext HTTP/2 preface split across reads") {
    using namespace rainy::networking::http;
    using namespace rainy::networking::http::http2;

    loopback_server fixture(server_options{});
    fixture.start();

    rainy::foundation::io::net::implements::deadline_stream wire;
    const auto limit = rainy::foundation::io::net::implements::after(std::chrono::seconds{2});
    wire.set_deadline(limit);
    REQUIRE_FALSE(wire.connect("127.0.0.1", fixture.port));
    const rainy::core::text::string_view preface{connection_preface};
    constexpr std::size_t split = 12;
    send_raw(wire, preface.substr(0, split));
    wire.set_deadline(rainy::foundation::io::net::implements::after(std::chrono::milliseconds{100}));
    std::error_code error;
    char byte{};
    CHECK(wire.read_some(rainy::foundation::io::mutable_buffer{&byte, 1}, error) == 0);
    CHECK(error == std::errc::timed_out);

    wire.set_deadline(limit);
    send_raw(wire, preface.substr(split));
    send_raw(wire, encode_frame(frame_type::settings, 0, 0, {}));
    CHECK(read_peer_frame(wire).header.type == frame_type::settings);
    const auto acknowledged = read_peer_frame(wire);
    CHECK(acknowledged.header.type == frame_type::settings);
    CHECK((acknowledged.header.flags & ack) != 0);
    send_raw(wire, encode_frame(frame_type::settings, ack, 0, {}));
}
