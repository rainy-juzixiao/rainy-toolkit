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
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/url.hpp>
#include <rainy/networking/websocket.hpp>
#include <rainy/networking/websocket/implements/frame.hpp>
#include <rainy/networking/websocket/implements/h2_transport.hpp>
#include <rainy/networking/websocket/implements/handshake.hpp>

namespace {
    using namespace rainy::networking::websocket;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::foundation::io::net::implements::after;

#if RAINY_HAS_OPENSSL
    string fixture_path(string_view file) {
        const string_view source = __FILE__;
        string path(source.substr(0, source.find_last_of("/\\") + 1));
        path += "../../http/tests/fixtures/";
        path.append(file.data(), file.size());
        return path;
    }

    server_options h2_options() {
        server_options options;
        options.host = "127.0.0.1";
        options.transport = transport_policy::http_2;
        options.tls = server_tls_options{fixture_path("localhost-cert.pem"), fixture_path("localhost-test-key.pem")};
        options.subprotocols = {"echo"};
        options.shutdown_timeout = std::chrono::seconds{2};
        options.idle_timeout = std::chrono::seconds{5};
        return options;
    }

    class running_server {
    public:
        explicit running_server(server_options config) : service(rainy::utility::move(config)) {}
        ~running_server() {
            service.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        void start(server::handler_type handler) {
            REQUIRE_FALSE(service.bind());
            port = service.local_address().port;
            REQUIRE(port != 0);
            worker.start([this, callback = rainy::utility::move(handler)]() mutable {
                error = service.serve(rainy::utility::move(callback));
            });
        }

        server service;
        std::uint16_t port{};
        std::error_code error;
        rainy::foundation::concurrency::thread worker;
    };

    class h2_peer {
    public:
        explicit h2_peer(std::uint16_t port) {
            using namespace rainy::foundation::io::net::ssl;
            context tls(method::tls_client);
            tls.set_verify_mode(verify_mode::peer);
            tls.set_alpn_protos({"h2"});
            REQUIRE_FALSE(rainy::foundation::io::net::implements::load_tls_trust(tls, fixture_path("localhost-cert.pem")));
            wire.set_deadline(after(std::chrono::seconds{4}));
            REQUIRE_FALSE(wire.connect("127.0.0.1", port));
            REQUIRE_FALSE(wire.handshake(tls, "localhost", true, "h2"));
            REQUIRE(wire.negotiated_protocol() == "h2");
            worker.start([this] { connection.run(wire); });
        }

        ~h2_peer() {
            connection.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        rainy::networking::http::request_target target(string_view path) {
            rainy::networking::http::request_target value;
            value.scheme("https").host("127.0.0.1").path(path);
            return value;
        }

        auto open(string_view path, string_view protocol = "websocket") {
            rainy::networking::http::header_fields fields;
            REQUIRE(rainy::networking::http::http2::encode_connect_fields(
                target(path), protocol, {{"sec-websocket-version", "13"}, {"sec-websocket-protocol", "echo"}}, fields));
            return connection.open_connect(protocol, rainy::utility::move(fields), after(std::chrono::seconds{4}), status, error);
        }

        rainy::networking::http::http1::connection wire;
        rainy::networking::http::http2::connection connection{true, 65536, 65536, std::chrono::seconds{4}};
        rainy::foundation::concurrency::thread worker;
        std::uint16_t status{};
        std::error_code error;
    };
#endif
}

TEST_CASE("WebSocket HTTP/2 policy rejects cleartext", "[websocket-h2]") {
    client_options options;
    options.transport = transport_policy::http_2;
    client agent(options);
    CHECK(agent.connect("ws://127.0.0.1/echo").error() == std::errc::protocol_not_supported);
    CHECK(agent.negotiated_transport() == transport_policy::automatic);
    server_options server_config;
    server_config.transport = transport_policy::http_2;
    server_config.host = "127.0.0.1";
    server service(server_config);
    CHECK(service.bind() == std::errc::protocol_not_supported);
}

#if RAINY_HAS_OPENSSL
TEST_CASE("WebSocket HTTP/2 multiplexes three tunnels with a regular GET", "[websocket-h2]") {
    rainy::core::concurrency::atomic<bool> abnormal_close{false};
    running_server fixture(h2_options());
    fixture.start([&](std::error_code error, server::connection &peer) {
        message received;
        if (!error && peer.path() == "/no-close") {
            abnormal_close.store(peer.receive(received).error() == std::errc::connection_aborted);
            return;
        }
        while (!error && peer.receive(received)) {
            if (!peer.send(received.type, received.data)) {
                return;
            }
        }
    });

    h2_peer peer(fixture.port);
    REQUIRE_FALSE(peer.connection.wait_for_connect(after(std::chrono::seconds{4})));
    auto a = peer.open("/a");
    REQUIRE(a);
    CHECK(peer.status == 200);
    auto b = peer.open("/b");
    REQUIRE(b);
    auto c = peer.open("/c");
    REQUIRE(c);

    const auto ordinary = peer.connection.send(rainy::networking::http::request{"GET", peer.target("/ordinary")},
                                               after(std::chrono::seconds{4}));
    REQUIRE(ordinary);
    CHECK(ordinary->status() == rainy::networking::http::http_code::not_found);

    auto unsupported = peer.open("/unknown", "unknown");
    CHECK_FALSE(unsupported);
    CHECK(peer.status == 501);

    using namespace rainy::networking::websocket::implements;
    h2_transport one(*a);
    h2_transport two(*b);
    h2_transport three(*c);
    const auto limit = after(std::chrono::seconds{4});
    one.set_deadline(limit);
    two.set_deadline(limit);
    three.set_deadline(limit);
    const string large(70000, 'x');
    REQUIRE_FALSE(write_frame(one, opcode::binary, large, true));
    REQUIRE_FALSE(write_frame(two, opcode::text, "second", true));
    REQUIRE_FALSE(write_frame(three, opcode::text, "third", true));
    frame reply;
    string pending;
    REQUIRE_FALSE(read_frame(two, pending, reply, false, false, 65536));
    CHECK(reply.payload == "second");
    REQUIRE_FALSE(read_frame(three, pending, reply, false, false, 65536));
    CHECK(reply.payload == "third");
    REQUIRE_FALSE(read_frame(one, pending, reply, false, false, large.size()));
    CHECK(reply.payload == large);

    auto invalid = peer.open("/invalid-masking");
    REQUIRE(invalid);
    h2_transport invalid_channel(*invalid);
    invalid_channel.set_deadline(limit);
    REQUIRE_FALSE(write_frame(invalid_channel, opcode::text, "unmasked", false));
    while (!invalid->failed() && invalid->wait_readable(limit)) {
        char discarded[128];
        invalid->read_some({discarded, sizeof(discarded)}, peer.error);
        if (peer.error || invalid->closed()) {
            break;
        }
    }
    CHECK(invalid->failed());

    a->reset(std::make_error_code(std::errc::connection_aborted));
    char byte;
    CHECK(a->read_some({&byte, 1}, peer.error) == 0);
    CHECK(peer.error == std::errc::connection_aborted);
    REQUIRE_FALSE(write_frame(two, opcode::ping, "probe", true));
    REQUIRE_FALSE(read_frame(two, pending, reply, false, false, 65536));
    CHECK(reply.code == opcode::pong);
    CHECK(reply.payload == "probe");

    auto no_close = peer.open("/no-close");
    REQUIRE(no_close);
    no_close->close_write();
    REQUIRE(no_close->wait_readable(after(std::chrono::seconds{2})));

    fixture.service.stop();
    REQUIRE_FALSE(read_frame(three, pending, reply, false, false, 65536));
    REQUIRE(reply.code == opcode::close);
    REQUIRE(reply.payload.size() >= 2);
    CHECK(read_close_code(reply.payload) == 1001);
    b->close_write();
    c->close_write();
    fixture.worker.join();
    CHECK(abnormal_close.load());
    CHECK_FALSE(fixture.error);
}

TEST_CASE("WebSocket HTTP/2 stream credit returns would-block before the handler reads", "[websocket-h2]") {
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable ready;
    bool release = false;
    running_server fixture(h2_options());
    fixture.start([&](std::error_code error, server::connection &peer) {
        if (!error) {
            rainy::foundation::concurrency::unique_lock lock(mutex);
            ready.wait_for(lock, std::chrono::seconds{4}, [&] { return release; });
            lock.unlock();
            message received;
            static_cast<void>(peer.receive(received));
        }
    });
    h2_peer peer(fixture.port);
    auto stream = peer.open("/limited");
    REQUIRE(stream);
    const string bytes(65536, '\0');
    std::size_t sent = 0;
    for (unsigned i = 0; i != 4; ++i) {
        const auto count = stream->write_some({bytes.data() + sent, bytes.size() - sent}, peer.error);
        REQUIRE_FALSE(peer.error);
        sent += count;
    }
    CHECK(sent == 65535);
    CHECK(stream->write_some({bytes.data(), 1}, peer.error) == 0);
    CHECK(peer.error == std::errc::operation_would_block);
    stream->reset(std::make_error_code(std::errc::connection_aborted));
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
    }
    ready.notify_all();
}

TEST_CASE("WebSocket reconnects once when the HTTP/2 peer does not advertise extended CONNECT", "[websocket-h2]") {
    using rainy::foundation::io::net::implements::deadline_listener;
    using rainy::foundation::io::net::implements::transport_address;
    using rainy::foundation::io::net::ssl::context;
    using rainy::foundation::io::net::ssl::method;

    bool allow_fallback = true;
    bool advertise = false;
    SECTION("automatic reconnects with HTTP/1.1") {}
    SECTION("HTTP/2 only reports unsupported") {
        allow_fallback = false;
    }
    SECTION("An enabled HTTP/2 peer without a handler returns 501") {
        allow_fallback = false;
        advertise = true;
    }
    context tls(method::tls_server);
    using rainy::foundation::io::net::implements::load_tls_identity;
    REQUIRE_FALSE(load_tls_identity(tls, fixture_path("localhost-cert.pem"), fixture_path("localhost-test-key.pem"), true));
    tls.set_alpn_protos({"h2", "http/1.1"});
    deadline_listener listener;
    transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    rainy::core::concurrency::atomic<bool> stop{false};
    unsigned accepted = 0;
    std::error_code result;
    rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        for (unsigned index = 0; index < (allow_fallback ? 2u : 1u); ++index) {
            rainy::networking::http::http1::connection wire;
            result = listener.accept(wire, stop, after(std::chrono::seconds{3}));
            if (result) {
                return;
            }
            ++accepted;
            wire.set_deadline(after(std::chrono::seconds{3}));
            result = wire.handshake(tls, {}, false, {});
            if (result) {
                return;
            }
            if (index == 0 && wire.negotiated_protocol() == "h2") {
                rainy::networking::http::http2::connection h2(false, 65536, 65536, std::chrono::seconds{3}, false, advertise);
                static_cast<void>(h2.run(wire));
            } else if (index == 1 && wire.negotiated_protocol() == "http/1.1") {
                rainy::networking::http::request request;
                string selected;
                result = rainy::networking::websocket::implements::accept_upgrade(wire, {}, request, selected);
            } else {
                result = std::make_error_code(std::errc::protocol_error);
            }
            if (result) {
                return;
            }
        }
    });

    char digits[5];
    const auto to_port = rainy::core::text::to_chars(digits, digits + sizeof(digits), address.port);
    string url = "wss://127.0.0.1:";
    url.append(digits, static_cast<std::size_t>(to_port.ptr - digits));
    url += "/echo";
    {
        client_options config;
        config.tls.ca_file = fixture_path("localhost-cert.pem");
        config.tls.server_name = "localhost";
        config.handshake_timeout = std::chrono::seconds{3};
        config.transport = allow_fallback ? transport_policy::automatic : transport_policy::http_2;
        client agent(config);
        const auto connected = agent.connect(url);
        if (allow_fallback) {
            REQUIRE(connected);
            CHECK(agent.negotiated_transport() == transport_policy::http_1_1);
        } else if (advertise) {
            CHECK(connected.error() == std::errc::protocol_error);
            CHECK(agent.handshake_status() == 501);
        } else {
            CHECK(connected.error() == std::errc::protocol_not_supported);
        }
    }
    worker.join();
    CHECK_FALSE(result);
    CHECK(accepted == (allow_fallback ? 2u : 1u));
}
#endif
