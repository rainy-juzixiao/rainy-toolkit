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
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/websocket.hpp>
#include <rainy/networking/websocket/implements/frame.hpp>
#include <rainy/networking/websocket/implements/h1_transport.hpp>
#include <rainy/networking/websocket/implements/handshake.hpp>
#include <rainy/networking/websocket/implements/base64.hpp>
#include <rainy/networking/websocket/implements/sha1.hpp>

namespace rainy::networking::websocket::test {
    template <typename... Ty>
    rain_fn read_frame(http::http1::connection &wire, Ty &&...args) -> std::error_code {
        implements::h1_transport channel(wire);
        return implements::read_frame(channel, utility::forward<Ty>(args)...);
    }

    template <typename... Ty>
    rain_fn write_frame(http::http1::connection &wire, Ty &&...args) -> std::error_code {
        implements::h1_transport channel(wire);
        return implements::write_frame(channel, utility::forward<Ty>(args)...);
    }

    using foundation::io::net::implements::after;

    inline core::text::string url(std::uint16_t port, core::text::string_view scheme = "ws",
                                  core::text::string_view target = "/") {
        char digits[5];
        const auto converted = core::text::to_chars(digits, digits + sizeof(digits), port);
        core::text::string output(scheme);
        output += "://127.0.0.1:";
        output.append(digits, static_cast<std::size_t>(converted.ptr - digits));
        output.append(target.data(), target.size());
        return output;
    }

    inline server_options local_options() {
        server_options options;
        options.host = "127.0.0.1";
        options.idle_timeout = std::chrono::seconds{2};
        options.shutdown_timeout = std::chrono::seconds{1};
        return options;
    }

    class running_server {
    public:
        explicit running_server(server_options options = local_options()) : service{utility::move(options)} {
        }

        ~running_server() {
            stop();
        }

        void start(server::handler_type callback) {
            REQUIRE_FALSE(service.bind());
            port = service.local_address().port;
            REQUIRE(port != 0);
            worker_.start([this, handler = utility::move(callback)]() mutable {
                error = service.serve(utility::move(handler));
            });
        }

        void stop() {
            if (worker_.joinable()) {
                service.stop();
                worker_.join();
            }
        }

        server service;
        std::uint16_t port{};
        std::error_code error;

    private:
        foundation::concurrency::thread worker_;
    };

    class raw_server {
    public:
        template <typename Fx>
        explicit raw_server(Fx handler) {
            foundation::io::net::implements::transport_address address;
            REQUIRE_FALSE(listener_.bind({"127.0.0.1", 0}, address));
            port = address.port;
            worker_.start([this, handler = utility::move(handler)]() mutable {
                http::http1::connection peer;
                error = listener_.accept(peer, stop_, after(std::chrono::seconds{3}));
                if (!error) {
                    peer.set_deadline(after(std::chrono::seconds{3}));
                    peer.set_cancel_flag(stop_);
                    error = handler(peer);
                }
            });
        }

        ~raw_server() {
            stop_.store(true);
            join();
        }

        void join() {
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        std::uint16_t port{};
        std::error_code error;

    private:
        core::concurrency::atomic<bool> stop_{false};
        foundation::io::net::implements::deadline_listener listener_;
        foundation::concurrency::thread worker_;
    };

    inline std::error_code write(http::http1::connection &peer, core::text::string_view bytes) {
        std::error_code error;
        const auto count = foundation::io::write(peer, foundation::io::const_buffer{bytes.data(), bytes.size()}, error);
        return !error && count != bytes.size() ? std::make_error_code(std::errc::io_error) : error;
    }

    inline void connect(http::http1::connection &peer, std::uint16_t port) {
        peer.set_deadline(after(std::chrono::seconds{3}));
        REQUIRE_FALSE(peer.connect("127.0.0.1", port));
    }

    inline constexpr core::text::string_view standard_request =
        "GET /echo HTTP/1.1\r\nHost: localhost\r\nUpgrade: WebSocket\r\nConnection: keep-alive, UpGrAdE\r\n"
        "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";

    inline http::response response_head(http::http1::connection &peer) {
        std::error_code error;
        const auto head = peer.input.head(peer, error, 65536);
        REQUIRE_FALSE(error);
        http::response response;
        http::http1::response_framing framing{};
        std::size_t size{};
        REQUIRE(http::http1::parse_response_head(head, response, size, framing, "GET", error));
        return response;
    }

    inline void upgrade(http::http1::connection &peer, std::uint16_t port) {
        connect(peer, port);
        REQUIRE_FALSE(write(peer, standard_request));
        REQUIRE(response_head(peer).status() == http::http_code::switching_protocols);
    }

    inline void echo(std::error_code error, server::connection &connection) {
        message input;
        while (!error && connection.receive(input)) {
            if (const auto sent = connection.send(input.type, input.data); !sent) {
                break;
            }
        }
    }
}

using namespace rainy::networking::websocket;

TEST_CASE("WebSocket uses the RFC accept vector without TLS primitives", "[websocket-handshake]") {
    CHECK(implements::valid_key("dGhlIHNhbXBsZSBub25jZQ=="));
    CHECK_FALSE(implements::valid_key("dGhlIHNhbXBsZSBub25jZR=="));
    CHECK_FALSE(implements::valid_key("dGhlIHNhbXBsZSBub25jZ==="));
    CHECK(implements::accept_key("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
    CHECK(implements::base64(implements::sha1("abc")) == "qZk+NkcGgWq6PiVxeFDCbJzQ2J0=");
}

TEST_CASE("WebSocket server validates the requested upgrade", "[websocket-handshake]") {
    test::running_server fixture;
    fixture.start(test::echo);
    rainy::networking::http::http1::connection peer;
    test::connect(peer, fixture.port);

    rainy::core::text::string request(test::standard_request);
    auto expected = rainy::networking::http::http_code::switching_protocols;
    SECTION("RFC request") {
        CHECK(request.find("Upgrade: WebSocket") != rainy::core::text::string::npos);
    }
    SECTION("Unsupported version") {
        request.replace(request.find("13"), 2, "12");
        expected = rainy::networking::http::http_code::upgrade_required;
    }
    SECTION("Invalid key") {
        request.replace(request.find("dGhl"), 4, "????");
        expected = rainy::networking::http::http_code::bad_request;
    }
    SECTION("Missing Upgrade") {
        request.erase(request.find("Upgrade: WebSocket"), sizeof("Upgrade: WebSocket\r\n") - 1);
        expected = rainy::networking::http::http_code::bad_request;
    }
    REQUIRE_FALSE(test::write(peer, request));
    const auto response = test::response_head(peer);
    REQUIRE(response.status() == expected);
    if (expected == rainy::networking::http::http_code::switching_protocols) {
        CHECK(response.headers()[2].value == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
    } else if (expected == rainy::networking::http::http_code::upgrade_required) {
        REQUIRE_FALSE(response.headers().empty());
        CHECK(response.headers()[1].name == "Sec-WebSocket-Version");
        CHECK(response.headers()[1].value == "13");
    }
}

TEST_CASE("WebSocket client fails a rejected, malformed, or stalled upgrade", "[websocket-handshake]") {
    rainy::core::text::string_view reply;
    bool stalled = false;
    std::uint16_t status = 0;
    SECTION("HTTP status is not 101") {
        status = 400;
        reply = "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\n\r\n";
    }
    SECTION("The accept key is invalid") {
        status = 101;
        reply = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: upgrade\r\nSec-WebSocket-Accept: invalid\r\n\r\n";
    }
    SECTION("The server never completes the handshake") {
        stalled = true;
    }
    test::raw_server fixture([&](rainy::networking::http::http1::connection &peer) {
        std::error_code error;
        const auto head = peer.input.head(peer, error, 65536);
        if (error) {
            return error;
        }
        if (stalled) {
            char byte;
            static_cast<void>(peer.read_some({&byte, 1}, error));
            return error;
        }
        return test::write(peer, reply);
    });
    client_options options;
    options.handshake_timeout = std::chrono::milliseconds{250};
    client agent(options);
    const auto connected = agent.connect(test::url(fixture.port));
    CHECK_FALSE(connected);
    CHECK(connected.error() == (stalled ? std::errc::timed_out : std::errc::protocol_error));
    CHECK(agent.handshake_status() == status);
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket client exchanges text and binary messages with the negotiated subprotocol", "[websocket-client]") {
    auto server_config = test::local_options();
    server_config.subprotocols = {"preferred", "second"};
    rainy::core::concurrency::atomic<bool> metadata{false};
    test::running_server fixture(server_config);
    fixture.start([&](std::error_code error, server::connection &connection) {
        metadata.store(!error && connection.path() == "/echo" && connection.query() == "room=1" &&
                       connection.header("origin") == "https://example.test" &&
                       connection.header("user-agent") == "rainy-websocket-test");
        test::echo(error, connection);
    });
    client_options options;
    options.subprotocols = {"second", "preferred"};
    options.origin = "https://example.test";
    options.user_agent = "rainy-websocket-test";
    client agent(options);
    REQUIRE(agent.connect(test::url(fixture.port, "ws", "/echo?room=1")));
    CHECK(agent.subprotocol() == "preferred");
    REQUIRE(agent.send(message_type::text, "snowman \xe2\x98\x83"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::text);
    CHECK(reply.data == "snowman \xe2\x98\x83");
    const rainy::core::text::string binary(65536, '\0');
    REQUIRE(agent.send(message_type::binary, binary));
    REQUIRE(agent.receive(reply));
    CHECK(reply.type == message_type::binary);
    CHECK(reply.data == binary);
    CHECK(metadata.load());
    REQUIRE(agent.close());
    CHECK_FALSE(agent.is_open());

    client_options other_options;
    other_options.subprotocols = {"unmatched"};
    client unmatched(other_options);
    REQUIRE(unmatched.connect(test::url(fixture.port)));
    CHECK(unmatched.subprotocol().empty());
    REQUIRE(unmatched.close());
}

TEST_CASE("WebSocket client handles a coalesced first frame and pongs between fragments", "[websocket-client]") {
    test::raw_server fixture([](rainy::networking::http::http1::connection &peer) {
        std::error_code error;
        rainy::networking::http::request request;
        const auto head = peer.input.head(peer, error, 65536);
        if (error) {
            return error;
        }
        std::size_t length{};
        bool chunked{};
        if (!rainy::networking::http::http1::parse_request_head(head, request, length, chunked, error)) {
            return error;
        }
        rainy::core::text::string reply_head =
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: upgrade\r\nSec-WebSocket-Accept: ";
        reply_head += implements::accept_key(request.header("Sec-WebSocket-Key"));
        reply_head += "\r\n\r\n";
        constexpr char frames[]{"\x01\x02" "he" "\x89\x01" "p" "\x80\x03" "llo"};
        reply_head.append(frames, sizeof(frames) - 1);
        if ((error = test::write(peer, reply_head))) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::frame reply;
        if (const auto error = test::read_frame(peer, pending, reply, true, false, 125)) {
            return error;
        }
        return reply.code == implements::opcode::pong && reply.payload == "p"
                   ? std::error_code{} : std::make_error_code(std::errc::protocol_error);
    });
    client agent;
    REQUIRE(agent.connect(test::url(fixture.port)));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.data == "hello");
    fixture.join();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket client closes on invalid UTF-8 or oversized fragmented input", "[websocket-client]") {
    constexpr char invalid[]{"\x81\x02\xc0\x80"};
    constexpr char oversized[]{"\x01\x02" "ab" "\x80\x02" "cd"};
    rainy::core::text::string_view input{invalid, sizeof(invalid) - 1};
    auto expected = std::errc::illegal_byte_sequence;
    auto status = close_code::invalid_payload;
    SECTION("Invalid UTF-8") {
        CHECK(input.size() == 4);
    }
    SECTION("Fragments exceed the message limit") {
        input = {oversized, sizeof(oversized) - 1};
        expected = std::errc::message_size;
        status = close_code::message_too_big;
    }
    test::raw_server fixture([&](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        rainy::core::text::string selected;
        if (const auto error = implements::accept_upgrade(peer, {}, request, selected)) {
            return error;
        }
        if (const auto error = test::write(peer, input)) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::frame reply;
        if (const auto error = test::read_frame(peer, pending, reply, true, false, 125)) {
            return error;
        }
        return reply.code == implements::opcode::close && reply.payload.size() >= 2 &&
                       implements::read_close_code(reply.payload) == static_cast<std::uint16_t>(status)
                   ? std::error_code{} : std::make_error_code(std::errc::protocol_error);
    });
    client_options options;
    options.max_message_size = 3;
    client agent(options);
    REQUIRE(agent.connect(test::url(fixture.port)));
    message reply;
    CHECK(agent.receive(reply).error() == expected);
    CHECK_FALSE(agent.is_open());
    fixture.join();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket client idle receive has a deadline", "[websocket-client]") {
    test::running_server fixture;
    fixture.start(test::echo);
    client_options options;
    options.idle_timeout = std::chrono::milliseconds{100};
    client agent(options);
    REQUIRE(agent.connect(test::url(fixture.port)));
    message reply;
    CHECK(agent.receive(reply).error() == std::errc::timed_out);
    CHECK_FALSE(agent.is_open());
}

#if RAINY_HAS_OPENSSL
TEST_CASE("WebSocket client exchanges a message over verified TLS", "[websocket-client]") {
    const rainy::core::text::string_view source = __FILE__;
    const auto directory = source.substr(0, source.find_last_of("/\\") + 1);
    rainy::core::text::string root(directory);
    server_tls_options identity;
    identity.certificate_chain_file = root + "../../http/tests/fixtures/localhost-cert.pem";
    identity.private_key_file = root + "../../http/tests/fixtures/localhost-test-key.pem";
    auto server_config = test::local_options();
    auto expected = transport_policy::http_2;
    SECTION("TLS automatic mode negotiates HTTP/2") {}
    SECTION("Automatic client reconnects to an HTTP/1.1 TLS listener") {
        server_config.transport = transport_policy::http_1_1;
        expected = transport_policy::http_1_1;
    }
    server_config.tls = identity;
    rainy::core::concurrency::atomic<bool> authenticated{false};
    test::running_server fixture(server_config);
    fixture.start([&](std::error_code error, server::connection &connection) {
        authenticated.store(!error && connection.header("authorization") == "Bearer test-token");
        test::echo(error, connection);
    });

    client_options options;
    options.tls.ca_file = identity.certificate_chain_file;
    options.tls.server_name = "localhost";
    options.authorization = "Bearer test-token";
    client agent(options);
    const auto connected = agent.connect(test::url(fixture.port, "wss"));
    CAPTURE(connected.error().message());
    REQUIRE(connected);
    CHECK(agent.negotiated_transport() == expected);
    REQUIRE(agent.send(message_type::text, "secure"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.data == "secure");
    CHECK(authenticated.load());
    REQUIRE(agent.close());
    CHECK(agent.negotiated_transport() == transport_policy::automatic);
}
#endif

TEST_CASE("WebSocket server handles simultaneous connections independently", "[websocket-server]") {
    test::running_server fixture;
    fixture.start(test::echo);
    client first;
    client second;
    REQUIRE(first.connect(test::url(fixture.port)));
    REQUIRE(second.connect(test::url(fixture.port)));
    REQUIRE(first.send(message_type::text, "first"));
    REQUIRE(second.send(message_type::text, "second"));
    message one;
    message two;
    REQUIRE(second.receive(two));
    REQUIRE(first.receive(one));
    CHECK(one.data == "first");
    CHECK(two.data == "second");
    REQUIRE(first.close());
    REQUIRE(second.close());
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket server survives a throwing handler", "[websocket-server]") {
    test::running_server fixture;
    fixture.start([](std::error_code error, server::connection &connection) {
        if (!error && connection.path() == "/fail") {
            throw std::errc::invalid_argument;
        }
        test::echo(error, connection);
    });

    rainy::networking::http::http1::connection failed;
    test::connect(failed, fixture.port);
    rainy::core::text::string request(test::standard_request);
    request.replace(request.find("/echo"), 5, "/fail");
    REQUIRE_FALSE(test::write(failed, request));
    REQUIRE(test::response_head(failed).status() == rainy::networking::http::http_code::switching_protocols);
    auto pending = failed.input.release_buffered();
    implements::frame shutdown;
    REQUIRE_FALSE(test::read_frame(failed, pending, shutdown, false, false, 125));
    REQUIRE(shutdown.code == implements::opcode::close);
    REQUIRE(shutdown.payload.size() >= 2);
    CHECK(implements::read_close_code(shutdown.payload) == 1011);
    REQUIRE_FALSE(test::write_frame(failed, implements::opcode::close, shutdown.payload, true));

    client agent;
    REQUIRE(agent.connect(test::url(fixture.port)));
    REQUIRE(agent.send(message_type::text, "still serving"));
    message reply;
    REQUIRE(agent.receive(reply));
    CHECK(reply.data == "still serving");
    REQUIRE(agent.close());
}

TEST_CASE("WebSocket client close notifies the server exactly once", "[websocket-close]") {
    rainy::core::concurrency::atomic<bool> closed{false};
    test::running_server fixture;
    fixture.start([&](std::error_code error, server::connection &connection) {
        message input;
        closed.store(!error && connection.receive(input).error() == std::errc::operation_canceled && !connection.is_open());
    });
    client agent;
    REQUIRE(agent.connect(test::url(fixture.port)));
    REQUIRE(agent.close(close_code::normal));
    CHECK_FALSE(agent.is_open());
    fixture.stop();
    CHECK(closed.load());
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket client observes a server-initiated close", "[websocket-close]") {
    test::running_server fixture;
    fixture.start([](std::error_code error, server::connection &connection) {
        if (!error) {
            static_cast<void>(connection.close(close_code::normal, "done"));
        }
    });
    client agent;
    REQUIRE(agent.connect(test::url(fixture.port)));
    message input;
    CHECK(agent.receive(input).error() == std::errc::operation_canceled);
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket server stop sends going-away to an in-flight connection", "[websocket-close]") {
    test::running_server fixture;
    fixture.start(test::echo);
    rainy::networking::http::http1::connection peer;
    test::upgrade(peer, fixture.port);

    fixture.service.stop();
    auto pending = peer.input.release_buffered();
    implements::frame shutdown;
    REQUIRE_FALSE(test::read_frame(peer, pending, shutdown, false, false, 125));
    REQUIRE(shutdown.code == implements::opcode::close);
    REQUIRE(shutdown.payload.size() == 2);
    CHECK(implements::read_close_code(shutdown.payload) == 1001);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket client bounds the wait for a close acknowledgement", "[websocket-close]") {
    test::raw_server fixture([](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        rainy::core::text::string selected;
        if (const auto error = implements::accept_upgrade(peer, {}, request, selected)) {
            return error;
        }
        auto pending = peer.input.release_buffered();
        implements::frame close;
        if (const auto error = test::read_frame(peer, pending, close, true, false, 125)) {
            return error;
        }
        if (close.code != implements::opcode::close || close.payload.size() != 2 || implements::read_close_code(close.payload) != 1000) {
            return std::make_error_code(std::errc::protocol_error);
        }
        char byte;
        std::error_code error;
        static_cast<void>(peer.read_some({&byte, 1}, error));
        return error;
    });
    client agent;
    REQUIRE(agent.connect(test::url(fixture.port)));
    CHECK(agent.close().error() == std::errc::timed_out);
    CHECK_FALSE(agent.is_open());
    fixture.join();
    CHECK_FALSE(fixture.error);
}

#if RAINY_HAS_CXX20
TEST_CASE("WebSocket async receive can precede send and survives heartbeat", "[ws-async]") {
    test::running_server fixture;
    fixture.start(test::echo);
    async_options config;
    config.heartbeat_interval = std::chrono::milliseconds{20};
    config.pong_timeout = std::chrono::milliseconds{150};
    async_client agent(config);
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    auto incoming = agent.async_receive();
    rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{230});
    REQUIRE(agent.async_send(message_type::binary, {"a\0b", 3}).get());
    const auto reply = incoming.get();
    REQUIRE(reply);
    CHECK(reply.value.type == message_type::binary);
    CHECK(reply.value.data == rainy::core::text::string("a\0b", 3));
    auto pending = agent.async_receive();
    REQUIRE(agent.async_close().get());
    CHECK(pending.get().error == std::errc::operation_canceled);
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket heartbeat requires matching Pong", "[ws-async]") {
    test::raw_server fixture([](rainy::networking::http::http1::connection &peer) {
        rainy::networking::http::request request;
        rainy::core::text::string selected;
        if (auto ec = implements::accept_upgrade(peer, {}, request, selected)) {
            return ec;
        }
        auto pending = peer.input.release_buffered();
        implements::frame ping;
        if (auto ec = test::read_frame(peer, pending, ping, true, false, 125)) {
            return ec;
        }
        if (ping.code != implements::opcode::ping) {
            return std::make_error_code(std::errc::protocol_error);
        }
        auto ec = test::write_frame(peer, implements::opcode::pong, "wrong", false);
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{250});
        return ec;
    });
    async_options options;
    options.heartbeat_interval = std::chrono::milliseconds{20};
    options.pong_timeout = std::chrono::milliseconds{80};
    async_client agent(options);
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    CHECK(agent.async_receive().get().error == std::errc::timed_out);
    CHECK_FALSE(agent.is_open());
    fixture.join();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket async reconnect retains a waiting receive and explicit close disables retry", "[ws-async]") {
    rainy::core::concurrency::atomic<int> connections{0};
    test::running_server fixture;
    fixture.start([&](std::error_code error, server::connection &connection) {
        if (!error && ++connections == 1) {
            static_cast<void>(connection.close(close_code::service_restart, "restart"));
        } else if (!error) {
            static_cast<void>(connection.send(message_type::text, "back"));
            test::echo(error, connection);
        }
    });
    async_options options;
    options.reconnect_delay = std::chrono::milliseconds{25};
    options.reconnect_attempts = 2;
    async_client agent(options);
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    auto received = agent.async_receive().get();
    REQUIRE(received);
    CHECK(received.value.data == "back");
    REQUIRE(agent.async_close().get());
    rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{100});
    CHECK(connections.load() == 2);
    CHECK_FALSE(agent.is_open());
}

TEST_CASE("WebSocket destruction cancels even a just queued receive", "[ws-async]") {
    test::running_server fixture;
    fixture.start(test::echo);
    receive_result pending;
    {
        async_client agent;
        REQUIRE(agent.async_connect(test::url(fixture.port)).get());
        pending = agent.async_receive();
    }
    REQUIRE(pending.is_fulfilled());
    CHECK(pending.get().error == std::errc::operation_canceled);
}

TEST_CASE("WebSocket external destruction waits for worker thread exit", "[ws-async]") {
    using namespace std::chrono_literals;

    struct exit_state {
        rainy::core::concurrency::atomic<bool> entered{false};
        rainy::core::concurrency::atomic<bool> release{false};
        rainy::core::concurrency::atomic<bool> exited{false};
        rainy::core::concurrency::atomic<bool> returned{false};
    };

    struct exit_observer {
        rainy::core::memory::shared_ptr<exit_state> state;

        ~exit_observer() {
            if (state) {
                state->entered.store(true);
                const auto deadline = std::chrono::steady_clock::now() + 3s;
                while (!state->release.load() && std::chrono::steady_clock::now() < deadline) {
                    rainy::foundation::concurrency::this_thread::sleep_for(1ms);
                }
                state->exited.store(true);
            }
        }
    };

    test::running_server fixture;
    fixture.start(test::echo);
    auto agent = rainy::core::memory::make_nebula<async_client>();
    REQUIRE(agent->async_connect(test::url(fixture.port)).get());

    const auto state = rainy::core::memory::make_shared<exit_state>();
    const auto caller = rainy::core::layer::get_thread_id();
    const auto observed = agent->async_receive().then(
        [&](const received_message &reply) {
            if (!reply || rainy::core::layer::get_thread_id() == caller) {
                return false;
            }
            thread_local exit_observer observer;
            observer.state = state;
            return true;
        },
        rainy::foundation::coroutine::inline_executor());
    REQUIRE(agent->async_send(message_type::text, "exit observer").get());
    REQUIRE(observed.get());

    rainy::foundation::concurrency::thread destroyer([&] {
        agent.reset();
        state->returned.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!state->entered.load() && std::chrono::steady_clock::now() < deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(1ms);
    }
    const bool entered = state->entered.load();

    const auto observation_end = std::chrono::steady_clock::now() + 200ms;
    while (!state->returned.load() && std::chrono::steady_clock::now() < observation_end) {
        rainy::foundation::concurrency::this_thread::sleep_for(1ms);
    }
    const bool returned_early = state->returned.load();
    state->release.store(true);
    destroyer.join();
    const bool exited_on_return = state->exited.load();

    const auto exit_deadline = std::chrono::steady_clock::now() + 2s;
    while (!state->exited.load() && std::chrono::steady_clock::now() < exit_deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(1ms);
    }

    CHECK(entered);
    CHECK_FALSE(returned_early);
    CHECK(exited_on_return);
}

TEST_CASE("WebSocket async reader assembles extended payloads across reads", "[ws-async]") {
    test::running_server fixture;
    fixture.start(test::echo);
    async_client agent;
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    for (const auto size: {126u, 65536u}) {
        rainy::core::text::string data;
        data.resize(size, 'a');
        data.back() = 'z';
        auto reply = agent.async_receive();
        REQUIRE(agent.async_send(message_type::binary, data).get());
        auto received = reply.get();
        REQUIRE(received);
        CHECK(received.value.data.size() == size);
        CHECK(received.value.data == data);
    }
    REQUIRE(agent.async_close().get());
}

TEST_CASE("WebSocket async job admission bounds pending work and reserves one close", "[ws-async]") {
    rainy::core::concurrency::atomic<bool> accepted{false};
    test::raw_server fixture([&](rainy::networking::http::http1::connection &) {
        accepted.store(true);
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{700});
        return std::error_code{};
    });
    async_options options;
    options.connection.handshake_timeout = std::chrono::milliseconds{250};
    options.pending_job_limit = 2;
    async_client agent(options);
    const auto connecting = agent.async_connect(test::url(fixture.port));
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (!accepted.load() && std::chrono::steady_clock::now() < limit) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE(accepted.load());
    const auto queued = agent.async_send(message_type::text, "queued");
    const auto overflow = agent.async_send(message_type::text, "overflow");
    const auto refused_receive = agent.async_receive();
    CHECK_FALSE(overflow.is_pending());
    CHECK(overflow.get().error() == std::errc::resource_unavailable_try_again);
    CHECK_FALSE(refused_receive.is_pending());
    CHECK(refused_receive.get().error == std::errc::resource_unavailable_try_again);
    // Explicit close uses its reserved slot even while ordinary jobs are saturated.
    const auto closing = agent.async_close();
    const auto duplicate = agent.async_close();
    CHECK_FALSE(duplicate.is_pending());
    CHECK(duplicate.get().error() == std::errc::resource_unavailable_try_again);
    const auto connected = connecting.get();
    CHECK(connected.error() == std::errc::timed_out);
    CHECK(queued.get().error() == std::errc::not_connected);
    CHECK(closing.get().error() == std::errc::not_connected);
    fixture.join();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket async receive admission is bounded and recovers", "[ws-async]") {
    test::running_server fixture;
    fixture.start(test::echo);
    async_options options;
    options.pending_receive_limit = 2;
    async_client agent(options);
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    const auto first = agent.async_receive();
    const auto second = agent.async_receive();
    const auto overflow = agent.async_receive();
    CHECK_FALSE(overflow.is_pending());
    CHECK(overflow.get().error == std::errc::resource_unavailable_try_again);
    REQUIRE(agent.async_send(message_type::text, "one").get());
    auto incoming = first.get();
    REQUIRE(incoming);
    CHECK(incoming.value.data == "one");
    const auto third = agent.async_receive();
    CHECK(third.is_pending());
    REQUIRE(agent.async_send(message_type::text, "two").get());
    incoming = second.get();
    REQUIRE(incoming);
    CHECK(incoming.value.data == "two");
    const auto fourth = agent.async_receive();
    CHECK(fourth.is_pending());
    REQUIRE(agent.async_send(message_type::text, "three").get());
    incoming = third.get();
    REQUIRE(incoming);
    CHECK(incoming.value.data == "three");
    REQUIRE(agent.async_close().get());
    CHECK(fourth.get().error == std::errc::operation_canceled);
}

TEST_CASE("WebSocket async zero limits reject new ordinary operations", "[ws-async]") {
    async_options options;
    options.pending_job_limit = 0;
    options.pending_receive_limit = 0;
    async_client agent(options);
    const auto connecting = agent.async_connect("ws://127.0.0.1:1/");
    const auto sending = agent.async_send(message_type::text, "blocked");
    const auto incoming = agent.async_receive();
    CHECK_FALSE(connecting.is_pending());
    CHECK(connecting.get().error() == std::errc::resource_unavailable_try_again);
    CHECK_FALSE(sending.is_pending());
    CHECK(sending.get().error() == std::errc::resource_unavailable_try_again);
    CHECK_FALSE(incoming.is_pending());
    CHECK(incoming.get().error == std::errc::resource_unavailable_try_again);
    // The reserved close path remains usable even when the ordinary job limit is zero.
    CHECK(agent.async_close().get().error() == std::errc::not_connected);
}

TEST_CASE("WebSocket async explicit close cancels a pending reconnect", "[ws-async]") {
    rainy::core::concurrency::atomic<int> connections{0};
    test::running_server fixture;
    fixture.start([&](std::error_code error, server::connection &connection) {
        if (!error && ++connections == 1) {
            static_cast<void>(connection.close(close_code::service_restart, "restart"));
        } else if (!error) {
            test::echo(error, connection);
        }
    });
    async_options options;
    options.reconnect_delay = std::chrono::milliseconds{250};
    options.reconnect_attempts = 4;
    async_client agent(options);
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{3};
    while (agent.is_open() && std::chrono::steady_clock::now() < limit) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE_FALSE(agent.is_open());
    CHECK(agent.async_close().get().error() == std::errc::not_connected);
    rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{400});
    CHECK(connections.load() == 1);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket close admitted inside a worker batch precedes a due retry", "[ws-async]") {
    using namespace std::chrono_literals;
    rainy::core::concurrency::atomic<unsigned> connections{0};
    test::running_server fixture;
    fixture.start([&](std::error_code error, server::connection &connection) {
        if (!error && ++connections == 1) {
            static_cast<void>(connection.close(close_code::service_restart, "restart"));
        } else if (!error) {
            test::echo(error, connection);
        }
    });
    async_options options;
    options.reconnect_delay = 250ms;
    options.reconnect_attempts = 2;
    rainy::networking::http::async_result closing;
    async_client agent(options);
    REQUIRE(agent.async_connect(test::url(fixture.port)).get());
    const auto end = std::chrono::steady_clock::now() + 3s;
    while (agent.is_open() && std::chrono::steady_clock::now() < end) {
        rainy::foundation::concurrency::this_thread::sleep_for(1ms);
    }
    REQUIRE_FALSE(agent.is_open());

    // An already settled send can run the inline observer on the calling thread.
    // Only a worker observer controls the interval between dispatch and tick.
    const auto caller = rainy::core::layer::get_thread_id();
    bool queued = false;
    while (!queued && std::chrono::steady_clock::now() < end && !agent.is_open()) {
        const auto sent = agent.async_send(message_type::text, "offline");
        queued = sent.then(
                         [&](const rainy::networking::http::result &reply) {
                             if (rainy::core::layer::get_thread_id() == caller || reply.error() != std::errc::not_connected) {
                                 return false;
                             }
                             closing = agent.async_close();
                             rainy::foundation::concurrency::this_thread::sleep_for(300ms);
                             return true;
                         },
                         rainy::foundation::coroutine::inline_executor())
                     .get();
    }
    REQUIRE(queued);
    CHECK(closing.get().error() == std::errc::not_connected);
    CHECK(connections.load() == 1);
    fixture.stop();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket async destruction settles queued operations exactly once", "[ws-async]") {
    rainy::core::concurrency::atomic<bool> accepted{false};
    test::raw_server fixture([&](rainy::networking::http::http1::connection &) {
        accepted.store(true);
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{900});
        return std::error_code{};
    });
    async_options options;
    options.connection.handshake_timeout = std::chrono::milliseconds{400};
    options.pending_job_limit = 4;
    rainy::networking::http::async_result connecting;
    rainy::networking::http::async_result sending;
    receive_result incoming;
    rainy::core::concurrency::atomic<unsigned> connected_count{0};
    rainy::core::concurrency::atomic<unsigned> received_count{0};
    rainy::core::concurrency::atomic<unsigned> sent_count{0};
    {
        async_client agent(options);
        connecting = agent.async_connect(test::url(fixture.port));
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{3};
        while (!accepted.load() && std::chrono::steady_clock::now() < limit) {
            rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        REQUIRE(accepted.load());
        incoming = agent.async_receive();
        sending = agent.async_send(message_type::text, "queued");
        auto &executor = rainy::foundation::coroutine::inline_executor();
        connecting.then([&](const auto &) { connected_count.fetch_add(1); }, executor);
        incoming.then([&](const auto &) { received_count.fetch_add(1); }, executor);
        sending.then([&](const auto &) { sent_count.fetch_add(1); }, executor);
    }
    CHECK(connected_count.load() == 1);
    CHECK(received_count.load() == 1);
    CHECK(sent_count.load() == 1);
    REQUIRE_FALSE(connecting.is_pending());
    CHECK(connecting.get().error() == std::errc::timed_out);
    REQUIRE_FALSE(incoming.is_pending());
    CHECK(incoming.get().error == std::errc::operation_canceled);
    REQUIRE_FALSE(sending.is_pending());
    CHECK(sending.get().error() == std::errc::operation_canceled);
    fixture.join();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket destruction from a worker callback cancels the remaining active batch", "[ws-async]") {
    rainy::core::concurrency::atomic<bool> accepted{false};
    rainy::core::concurrency::atomic<bool> release{false};
    test::raw_server fixture([&](rainy::networking::http::http1::connection &peer) {
        accepted.store(true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
        while (!release.load() && std::chrono::steady_clock::now() < deadline) {
            rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        if (!release.load()) {
            return std::make_error_code(std::errc::timed_out);
        }
        return test::write(peer, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    });

    async_options options;
    options.connection.handshake_timeout = std::chrono::seconds{3};
    auto agent = rainy::core::memory::make_nebula<async_client>(options);
    const auto connecting = agent->async_connect(test::url(fixture.port));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!accepted.load() && std::chrono::steady_clock::now() < deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE(accepted.load());

    // The worker is still processing the handshake; both sends enter its next batch together.
    const auto first = agent->async_send(message_type::text, "first");
    const auto second = agent->async_send(message_type::text, "second");
    rainy::core::concurrency::atomic<unsigned> callbacks{0};
    const auto destroyed = first.then(
        [&](const rainy::networking::http::result &result) {
            ++callbacks;
            agent.reset();
            return !result;
        },
        rainy::foundation::coroutine::inline_executor());
    release.store(true);

    REQUIRE_FALSE(connecting.get());
    REQUIRE(destroyed.get());
    const auto settle_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (second.is_pending() && std::chrono::steady_clock::now() < settle_deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE_FALSE(second.is_pending());
    CHECK(second.get().error() == std::errc::operation_canceled);
    CHECK(callbacks.load() == 1);
    fixture.join();
    CHECK_FALSE(fixture.error);
}

TEST_CASE("Concurrent WebSocket close requests share only one reserved slot", "[ws-async]") {
    rainy::core::concurrency::atomic<bool> accepted{false};
    rainy::core::concurrency::atomic<bool> release{false};
    test::raw_server fixture([&](rainy::networking::http::http1::connection &peer) {
        accepted.store(true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{3};
        while (!release.load() && std::chrono::steady_clock::now() < deadline) {
            rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
        }
        if (!release.load()) {
            return std::make_error_code(std::errc::timed_out);
        }
        return test::write(peer, "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    });

    async_options options;
    options.connection.handshake_timeout = std::chrono::seconds{3};
    options.pending_job_limit = 1;
    async_client agent(options);
    const auto connecting = agent.async_connect(test::url(fixture.port));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{2};
    while (!accepted.load() && std::chrono::steady_clock::now() < deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE(accepted.load());

    rainy::networking::http::async_result first;
    rainy::networking::http::async_result second;
    rainy::core::concurrency::atomic<bool> start{false};
    auto submit_close = [&](rainy::networking::http::async_result &output) {
        while (!start.load()) {
            rainy::foundation::concurrency::this_thread::yield();
        }
        output = agent.async_close();
    };
    rainy::foundation::concurrency::thread a(rainy::foundation::concurrency::thread::policy::auto_join, [&] { submit_close(first); });
    rainy::foundation::concurrency::thread b(rainy::foundation::concurrency::thread::policy::auto_join, [&] { submit_close(second); });
    start.store(true);
    a.join();
    b.join();

    const bool first_pending = first.is_pending();
    const bool second_pending = second.is_pending();
    release.store(true);
    REQUIRE(first_pending != second_pending);
    CHECK((first_pending ? second : first).get().error() == std::errc::resource_unavailable_try_again);
    REQUIRE_FALSE(connecting.get());
    CHECK((first_pending ? first : second).get().error() == std::errc::not_connected);
    CHECK_FALSE(agent.is_open());
    fixture.join();
    CHECK_FALSE(fixture.error);
}
#endif
