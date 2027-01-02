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
#include <rainy/core/platform.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/server.hpp>

#if RAINY_HAS_OPENSSL
#if RAINY_USING_LINUX
#include <dirent.h>
#endif

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::foundation::io::net::implements::deadline_stream;

    string fixture_path(string_view name) {
        const string_view source = __FILE__;
        string path(source.substr(0, source.find_last_of("/\\") + 1));
        path.append(name.data(), name.size());
        return path;
    }

    server_tls_options identity() {
        return {fixture_path("fixtures/localhost-cert.pem"), fixture_path("fixtures/localhost-test-key.pem")};
    }

    server_options configuration(protocol_policy policy = protocol_policy::automatic) {
        server_options options;
        options.protocol = policy;
        options.tls = identity();
        options.request_timeout = std::chrono::seconds{2};
        return options;
    }

    class running_server {
    public:
        explicit running_server(const server_options &options) : service(options) {
        }

        ~running_server() {
            if (worker.joinable()) {
                stop();
            }
        }

        void start() {
            REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
            port = service.local_address().port;
            REQUIRE(port != 0);
            worker = rainy::foundation::concurrency::thread([this] { error = service.serve(); });
        }

        void stop() {
            service.stop();
            worker.join();
        }

        string url(string_view scheme = "https") const {
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            string result(scheme);
            result += "://127.0.0.1:";
            result.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return result;
        }

        server service;
        rainy::foundation::concurrency::thread worker;
        std::error_code error;
        std::uint16_t port{};
    };

    client_options trusted_client(protocol_policy policy = protocol_policy::http_1_1_only) {
        client_options options;
        options.protocol = policy;
        options.timeout = std::chrono::seconds{2};
        options.tls.ca_file = identity().certificate_chain_file;
        options.tls.server_name = "localhost";
        return options;
    }

    void connect(deadline_stream &wire, std::uint16_t port) {
        wire.set_deadline(rainy::foundation::io::net::implements::after(std::chrono::seconds{2}));
        REQUIRE_FALSE(wire.connect("127.0.0.1", port));
    }

    void send(deadline_stream &wire, string_view request) {
        std::error_code error;
        const rainy::foundation::io::const_buffer bytes{request.data(), request.size()};
        REQUIRE(rainy::foundation::io::write(wire, bytes, error) == request.size());
        REQUIRE_FALSE(error);
    }

    void check_close_notify(deadline_stream &wire) {
        char byte;
        std::error_code error;
        CHECK(wire.read_some(rainy::foundation::io::mutable_buffer{&byte, 1}, error) == 0);
        CHECK_FALSE(error);
    }

    void read_ok(http1::connection &peer) {
        std::error_code error;
        response reply;
        std::size_t length{};
        http1::response_framing framing{};
        const auto head = peer.input.head(peer, error, 65536);
        REQUIRE_FALSE(error);
        REQUIRE(http1::parse_response_head(head, reply, length, framing, "GET", error));
        REQUIRE(reply.status() == http_code::ok);
        CHECK(peer.input.body(peer, length, error) == "ok");
        REQUIRE_FALSE(error);
    }

#if RAINY_USING_LINUX
    std::size_t open_descriptors() {
        auto *directory = opendir("/proc/self/fd");
        REQUIRE(directory != nullptr);
        std::size_t count = 0;
        while (readdir(directory)) {
            ++count;
        }
        closedir(directory);
        return count;
    }
#endif
}

TEST_CASE("TLS server rejects incomplete identity and trust configuration at bind", "[server-tls]") {
    const auto tls_failure = rainy::foundation::io::net::implements::make_error_code(
        rainy::foundation::io::net::implements::transport_error::tls_failure);
    auto options = configuration();
    SECTION("Missing certificate") {
        options.tls->certificate_chain_file.clear();
    }
    SECTION("Missing key") {
        options.tls->private_key_file.clear();
    }
    SECTION("Missing both identity files") {
        options.tls = server_tls_options{};
    }
    SECTION("Client certificates require an explicit CA file") {
        options.tls->require_client_certificate = true;
    }
    SECTION("A configured CA file must load even when client certificates are optional") {
        options.tls->ca_file = fixture_path("fixtures/nonexistent-ca.pem");
    }
    server service(options);
    CHECK(service.bind({"127.0.0.1", 0}) == tls_failure);
    CHECK(service.listen_and_serve({"127.0.0.1", 0}) == tls_failure);
    CHECK(service.local_address().port == 0);
}

TEST_CASE("TLS server rejects unknown protocol policies", "[server-tls]") {
    auto options = configuration(static_cast<protocol_policy>(-1));
    server service(options);
    CHECK(service.bind({"127.0.0.1", 0}) == std::errc::protocol_not_supported);
    CHECK(service.local_address().port == 0);
}

TEST_CASE("TLS server sends and receives HTTP messages and survives a plaintext peer", "[server-tls]") {
    running_server host(configuration());
    host.service.get("/", [](const request &message) { return response{}.body(message.target().scheme()); });
    host.service.post("/", [](const request &message) { return response{}.body(message.body()); });
    host.start();

    client plain(host.url("http"), trusted_client());
    CHECK_FALSE(plain.get("/"));
    client secure(host.url(), trusted_client());
    const auto get = secure.get("/");
    REQUIRE(get);
    CHECK(get->body() == "https");
    const auto post = secure.post("/", "echo over TLS");
    REQUIRE(post);
    CHECK(post->body() == "echo over TLS");
#if RAINY_HAS_CXX20
    client async_secure(host.url(), trusted_client());
    auto pending = async_secure.async_post("/", "async TLS", "text/plain");
    REQUIRE(pending.get());
    CHECK(pending.get()->body() == "async TLS");
#endif
    host.stop();
    CHECK_FALSE(host.error);
}

TEST_CASE("TLS server selects ALPN according to its HTTP policy", "[server-tls]") {
    auto options = configuration();
    rainy::core::collections::vector<string> offer;
    string_view selected;
    SECTION("Automatic mode prefers HTTP/2 regardless of the client's order") {
        offer = {"http/1.1", "h2"};
        selected = "h2";
    }
    SECTION("Automatic mode negotiates HTTP/1.1 when it is the only choice") {
        offer = {"http/1.1"};
        selected = "http/1.1";
    }
    SECTION("HTTP/1.1-only server negotiates HTTP/1.1") {
        options.protocol = protocol_policy::http_1_1_only;
        offer = {"h2", "http/1.1"};
        selected = "http/1.1";
    }
    SECTION("Automatic mode accepts HTTP/1.1 without ALPN") {
        selected = {};
    }
    running_server host(options);
    host.service.get("/", [](const request &) { return response{}.body("ok"); });
    host.start();

    rainy::foundation::io::net::ssl::context context(rainy::foundation::io::net::ssl::method::tls_client);
    if (!offer.empty()) {
        context.set_alpn_protos(offer);
    }
    http1::connection peer;
    connect(peer, host.port);
    REQUIRE_FALSE(peer.handshake(context, "localhost", false, {}));
    CHECK(peer.negotiated_protocol() == selected);
    if (selected == "h2") {
        client agent(host.url(), trusted_client(protocol_policy::http_2_only));
        const auto reply = agent.get("/");
        REQUIRE(reply);
        CHECK(reply->version() == http_version::http_2);
        CHECK(reply->body() == "ok");
    } else {
        send(peer, "GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
        read_ok(peer);
        check_close_notify(peer);
    }
}

TEST_CASE("HTTP/2-only server rejects HTTP/1.1 over cleartext and TLS", "[server-tls]") {
    auto options = configuration(protocol_policy::http_2_only);
    SECTION("Cleartext") {
        options.tls.reset();
    }
    SECTION("TLS") {
    }
    running_server host(options);
    host.service.get("/", [](const request &) { return response{}.body("ok"); });
    host.start();
    const auto url = host.url(options.tls ? "https" : "http");
    client incompatible(url, trusted_client());
    CHECK_FALSE(incompatible.get("/"));
    client compatible(url, trusted_client(protocol_policy::http_2_only));
    const auto reply = compatible.get("/");
    REQUIRE(reply);
    CHECK(reply->version() == http_version::http_2);
#if RAINY_HAS_CXX20
    client async_peer(url, trusted_client(protocol_policy::http_2_only));
    auto first = async_peer.async_get("/");
    auto second = async_peer.async_get("/");
    REQUIRE(first.get());
    REQUIRE(second.get());
    CHECK(first.get()->version() == http_version::http_2);
    CHECK(second.get()->body() == "ok");
#endif
}

TEST_CASE("TLS server requires a trusted client certificate when configured", "[server-tls]") {
    auto options = configuration();
    options.tls->require_client_certificate = true;
    options.tls->ca_file = identity().certificate_chain_file;
    running_server host(options);
    host.service.get("/", [](const request &) { return response{}.body("ok"); });
    host.start();

    auto authentication = trusted_client();
    client anonymous(host.url(), authentication);
    CHECK_FALSE(anonymous.get("/"));
    authentication.tls.client_certificate_file = identity().certificate_chain_file;
    authentication.tls.client_private_key_file = identity().private_key_file;
    client authenticated(host.url(), authentication);
    const auto reply = authenticated.get("/");
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    host.stop();
    CHECK_FALSE(host.error);
}

TEST_CASE("TLS server drains an in-flight reply and sends close_notify on stop", "[server-tls]") {
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool entered = false;
    bool release = false;
    running_server host(configuration());
    host.service.get("/", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait_for(lock, std::chrono::seconds{3}, [&] { return release; });
        return response{}.body("ok");
    });
    host.start();

    rainy::foundation::io::net::ssl::context context(rainy::foundation::io::net::ssl::method::tls_client);
    http1::connection peer;
    connect(peer, host.port);
    REQUIRE_FALSE(peer.handshake(context, "localhost", false, {}));
    send(peer, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        const bool ready = changed.wait_for(lock, std::chrono::seconds{1}, [&] { return entered; });
        host.service.stop();
        release = true;
        changed.notify_all();
        CHECK(ready);
    }
    read_ok(peer);
    check_close_notify(peer);
    host.stop();
    CHECK_FALSE(host.error);
}

TEST_CASE("TLS server interrupts overdue work without a close_notify", "[server-tls]") {
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool entered = false;
    bool release = false;
    auto options = configuration();
    options.shutdown_timeout = std::chrono::milliseconds{50};
    running_server host(options);
    host.service.get("/", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait_for(lock, std::chrono::seconds{3}, [&] { return release; });
        return response{}.body("ok");
    });
    host.start();

    rainy::foundation::io::net::ssl::context context(rainy::foundation::io::net::ssl::method::tls_client);
    http1::connection peer;
    connect(peer, host.port);
    REQUIRE_FALSE(peer.handshake(context, "localhost", false, {}));
    send(peer, "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        const bool ready = changed.wait_for(lock, std::chrono::seconds{1}, [&] { return entered; });
        CHECK(ready);
    }
    host.service.stop();
    char byte;
    std::error_code error;
    CHECK(peer.read_some(rainy::foundation::io::mutable_buffer{&byte, 1}, error) == 0);
    CHECK(error == rainy::foundation::io::net::implements::make_error_code(
                       rainy::foundation::io::net::implements::transport_error::tls_failure));
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
        changed.notify_all();
    }
    host.stop();
    CHECK_FALSE(host.error);
}

TEST_CASE("TLS server closes repeated connections without retaining descriptors", "[server-tls]") {
    auto options = configuration(protocol_policy::http_1_1_only);
    running_server host(options);
    host.service.get("/", [](const request &) { return response{}.body("ok"); });
    rainy::foundation::io::net::ssl::context context(rainy::foundation::io::net::ssl::method::tls_client);
#if RAINY_USING_LINUX
    const auto baseline = open_descriptors();
#endif
    host.start();
    for (unsigned i = 0; i < 24; ++i) {
        http1::connection peer;
        connect(peer, host.port);
        REQUIRE_FALSE(peer.handshake(context, "localhost", false, {}));
        send(peer, "GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
        read_ok(peer);
        check_close_notify(peer);
    }
    host.stop();
    CHECK_FALSE(host.error);
#if RAINY_USING_LINUX
    CHECK(open_descriptors() <= baseline);
#endif
}
#endif
