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
    template <typename... Args>
    std::error_code read_frame(http::http1::connection &wire, Args &&...args) {
        implements::h1_transport channel(wire);
        return implements::read_frame(channel, utility::forward<Args>(args)...);
    }

    template <typename... Args>
    std::error_code write_frame(http::http1::connection &wire, Args &&...args) {
        implements::h1_transport channel(wire);
        return implements::write_frame(channel, utility::forward<Args>(args)...);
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
        template <typename Handler>
        explicit raw_server(Handler handler) {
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
#if __has_include("../../../../../test_cert.pem") && __has_include("../../../../../test_key.pem")
    identity.certificate_chain_file = root + "../../../../../test_cert.pem";
    identity.private_key_file = root + "../../../../../test_key.pem";
#else
    identity.certificate_chain_file = root + "../../http/tests/fixtures/localhost-cert.pem";
    identity.private_key_file = root + "../../http/tests/fixtures/localhost-test-key.pem";
#endif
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
    REQUIRE(agent.connect(test::url(fixture.port, "wss")));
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
