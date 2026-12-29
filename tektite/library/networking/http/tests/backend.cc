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
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/buffer.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/networking/http/server.hpp>

namespace {
    rainy::core::text::string_view view(const rainy::core::text::string &text) {
        return {text.data(), text.size()};
    }

    struct running_server {
        explicit running_server(rainy::networking::http::server_options options = {}) : service(rainy::utility::move(options)) {
        }

        ~running_server() {
            service.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        void start() {
            REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
            port = service.local_address().port;
            REQUIRE(port != 0);
            worker.start([this] { serve_error = service.serve(); });
        }

        rainy::core::text::string url(rainy::core::text::string_view scheme = "http") const {
            rainy::core::text::string url(scheme);
            url += "://127.0.0.1:";
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            url.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return url;
        }

        rainy::foundation::io::net::ip::tcp::socket connect(rainy::foundation::io::io_context &context) const {
            rainy::foundation::io::net::ip::tcp::socket socket(context);
            socket.connect(
                rainy::foundation::io::net::ip::tcp::endpoint(rainy::foundation::io::net::ip::address_v4::loopback(), port));
            return socket;
        }

        rainy::networking::http::server service;
        std::uint16_t port{0};
        std::error_code serve_error;
        rainy::foundation::concurrency::thread worker;
    };

    void write(rainy::foundation::io::net::ip::tcp::socket &socket, rainy::core::text::string_view text) {
        std::error_code error;
        const auto written =
            rainy::foundation::io::write(socket, rainy::foundation::io::const_buffer{text.data(), text.size()}, error);
        REQUIRE_FALSE(error);
        REQUIRE(written == text.size());
    }

    rainy::networking::http::response read_head(rainy::foundation::io::net::ip::tcp::socket &socket,
                                                rainy::networking::http::http1::reader &reader,
                                                rainy::core::text::string_view method = "GET") {
        std::error_code error;
        const auto head = reader.head(socket, error);
        REQUIRE_FALSE(error);
        rainy::networking::http::response reply;
        std::size_t length{};
        rainy::networking::http::http1::response_framing framing{};
        REQUIRE(rainy::networking::http::http1::parse_response_head(view(head), reply, length, framing, method, error));
        return reply;
    }
}

TEST_CASE("HTTP backends dispatch methods, path parameters and status responses", "[http-backend]") {
    using namespace rainy::networking::http;

    running_server server;
    server.service.get("/items/fixed", [](const request &) {
        response reply;
        return reply.header("Content-Length", "1").header("Transfer-Encoding", "gzip").header("Connection", "close").body("fixed");
    });
    server.service.get("/items/{id}", [](const request &message) { return response{}.body(message.path_param("id")); });
    const auto echo = [](const request &message) { return response{}.body(view(message.body())); };
    server.service.post("/echo", echo).put("/echo", echo).patch("/echo", echo);
    server.service.delete_("/item", [](const request &) { return response{http_code::no_content}.body("suppressed"); });
    server.service.get("/cached", [](const request &) { return response{http_code::not_modified}.body("suppressed"); });
    server.service.get("/interim", [](const request &) { return response{http_code::continue_}; });
    server.service.get("/exception", [](const request &) -> response { throw 1; });
    server.start();

    client agent(view(server.url()));
    const auto absolute = server.url() + "/items/fixed";
    const auto fixed = agent.get(view(absolute));
    REQUIRE(fixed);
    CHECK(fixed->body() == "fixed");
    const auto param = agent.get("/items/123");
    REQUIRE(param);
    CHECK(param->body() == "123");
    const auto head = agent.head("/items/fixed");
    REQUIRE(head);
    CHECK(head->body().empty());
    REQUIRE(head->headers().size() == 1);
    CHECK(head->headers().front().value == "5");

    const auto wrong_method = agent.post("/items/fixed", "ignored");
    REQUIRE(wrong_method);
    CHECK(wrong_method->status() == http_code::method_not_allowed);
    CHECK(wrong_method->headers().front().value == "GET, HEAD");
    const auto missing = agent.get("/missing");
    REQUIRE(missing);
    CHECK(missing->status() == http_code::not_found);
    CHECK_FALSE(missing.error());

    const rainy::core::text::string large(1024 * 1024, 'x');
    const auto large_reply = agent.post("/echo", view(large), "text/plain", {{"Transfer-Encoding", "chunked"}});
    REQUIRE(large_reply);
    CHECK(large_reply->body() == large);
    const auto put = agent.put("/echo", "put");
    REQUIRE(put);
    CHECK(put->body() == "put");
    const auto patch = agent.patch("/echo", "patch");
    REQUIRE(patch);
    CHECK(patch->body() == "patch");

    const auto removed = agent.delete_("/item");
    REQUIRE(removed);
    CHECK(removed->status() == http_code::no_content);
    CHECK(removed->body().empty());
    const auto cached = agent.get("/cached");
    REQUIRE(cached);
    CHECK(cached->status() == http_code::not_modified);
    CHECK(cached->body().empty());
    const auto interim = agent.get("/interim");
    REQUIRE(interim);
    CHECK(interim->status() == http_code::internal_server_error);
    const auto failed = agent.get("/exception");
    REQUIRE(failed);
    CHECK(failed->status() == http_code::internal_server_error);
    CHECK_FALSE(failed.error());
    REQUIRE(agent.get("/items/fixed"));

    rainy::foundation::io::io_context context;
    auto legacy = server.connect(context);
    http1::reader reader;
    write(legacy, "GET /items/fixed HTTP/1.0\r\n\r\n");
    const auto reply = read_head(legacy, reader);
    CHECK(reply.version() == http_version::http_1_0);
    CHECK(reply.status() == http_code::ok);
}

TEST_CASE("HTTP server bounds and classifies wire requests", "[http-backend]") {
    using namespace rainy::networking::http;

    server_options limits;
    limits.max_request_header_size = 128;
    limits.max_request_body_size = 8;
    running_server server(limits);
    server.service.post("/", [](const request &message) { return response{}.body(view(message.body())); });
    server.start();

    rainy::foundation::io::io_context context;
    const auto send_head = [&](rainy::core::text::string_view text) {
        auto socket = server.connect(context);
        http1::reader reader;
        write(socket, text);
        return read_head(socket, reader, "POST").status();
    };
    CHECK(send_head("GET / HTTP/1.1\r\n\r\n") == http_code::bad_request);
    CHECK(send_head("POST / HTTP/1.1\r\nHost: example.test\r\nTransfer-Encoding: gzip\r\n\r\n") == http_code::not_implemented);
    CHECK(send_head("POST / HTTP/1.1\r\nHost: example.test\r\nContent-Length: 9\r\n\r\n") == http_code::payload_too_large);
    CHECK(send_head("POST / HTTP/1.1\r\nHost: example.test\r\nTransfer-Encoding: chunked\r\n\r\n9\r\n") ==
          http_code::payload_too_large);
    const auto oversized = rainy::core::text::string("GET / HTTP/1.1\r\nHost: example.test\r\nX-Pad: ") +
                           rainy::core::text::string(128, 'x') + "\r\n\r\n";
    CHECK(send_head(view(oversized)) == http_code::request_header_fields_too_large);
    CHECK(send_head("CONNECT example.test:443 HTTP/1.1\r\nHost: example.test:443\r\n\r\n") == http_code::method_not_allowed);
    CHECK(send_head("POST / HTTP/1.1\r\nHost: example.test\r\nContent-Type: text/plain\r\nContent-Length: 0\r\n\r\n") ==
          http_code::ok);
    CHECK(send_head("POST / HTTP/1.1\r\nHost: example.test\r\nContent-Length: 0\r\nExpect: unsupported\r\n\r\n") ==
          http_code::expectation_failed);

    auto socket = server.connect(context);
    http1::reader reader;
    write(socket, "POST / HTTP/1.1\r\nHost: example.test\r\nContent-Length: 3\r\nExpect: 100-continue\r\n\r\n");
    CHECK(read_head(socket, reader, "POST").status() == http_code::continue_);
    write(socket, "yes");
    CHECK(read_head(socket, reader, "POST").status() == http_code::ok);
    std::error_code error;
    CHECK(reader.body(socket, 3, error) == "yes");
    CHECK_FALSE(error);
}

TEST_CASE("HTTP client redirects preserve a 307 request and use the initial deadline", "[http-backend]") {
    using namespace rainy::networking::http;

    running_server server;
    server.service.post("/directory/start",
                        [](const request &) { return response{http_code::temporary_redirect}.header("Location", "../finish"); });
    server.service.post("/finish", [](const request &message) { return response{}.body(view(message.body())); });
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool release = false;
    server.service.get("/slow", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        changed.wait(lock, [&] { return release; });
        return response{};
    });
    server.start();

    const auto base = server.url() + "/directory/";
    client defaults(view(base));
    const auto original = defaults.post("start", "preserved");
    REQUIRE(original);
    CHECK(original->status() == http_code::temporary_redirect);

    client_options options;
    options.redirects = redirect_policy::same_origin;
    client redirects(view(base), options);
    const auto followed = redirects.post("start", "preserved");
    REQUIRE(followed);
    CHECK(followed->body() == "preserved");

    options.timeout = std::chrono::milliseconds{100};
    client impatient(view(base), options);
    const auto expired = impatient.get("/slow");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
    }
    changed.notify_all();
    CHECK(expired.error() == std::errc::timed_out);
    server.service.stop();
    server.worker.join();
    CHECK_FALSE(server.serve_error);
}

TEST_CASE("HTTP client reuses a socket and closes idle and close-delimited sockets", "[http-backend]") {
    using namespace rainy::networking::http;

    rainy::foundation::io::io_context context;
    rainy::foundation::io::net::ip::tcp::acceptor listener(
        context, rainy::foundation::io::net::ip::tcp::endpoint(rainy::foundation::io::net::ip::address_v4::loopback(), 0), true);
    const auto port = listener.local_endpoint().port();
    char digits[5];
    const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
    rainy::core::text::string base = "http://localhost:";
    base.append(digits, static_cast<std::size_t>(converted.ptr - digits));
    bool reused = false;
    bool closed = false;
    rainy::foundation::concurrency::thread peer(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        std::error_code error;
        auto socket = listener.accept(error);
        if (error) {
            return;
        }
        http1::reader reader;
        constexpr rainy::core::text::string_view fixed = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
        constexpr rainy::core::text::string_view chunked =
            "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n\r\n";
        for (int i = 0; i < 2; ++i) {
            const auto head = reader.head(socket, error);
            if (error || head.empty()) {
                break;
            }
            const auto reply = i == 0 ? fixed : chunked;
            rainy::foundation::io::write(socket, rainy::foundation::io::const_buffer{reply.data(), reply.size()}, error);
            if (error) {
                return;
            }
            reused = i == 1;
        }
        char byte{};
        closed = socket.read_some(rainy::foundation::io::mutable_buffer{&byte, 1}, error) == 0 && !error;
        socket.close(error);
        auto last = listener.accept(error);
        if (error) {
            return;
        }
        http1::reader last_reader;
        static_cast<void>(last_reader.head(last, error));
        if (!error) {
            constexpr rainy::core::text::string_view close_delimited = "HTTP/1.0 200 OK\r\n\r\nlast";
            rainy::foundation::io::write(last, rainy::foundation::io::const_buffer{close_delimited.data(), close_delimited.size()},
                                         error);
        }
    });

    client_options options;
    options.timeout = std::chrono::milliseconds{1200};
    client agent(view(base), options);
    const auto first = agent.get("/");
    const auto second = agent.get("/");
    agent.close_idle_connections();
    const auto third = agent.get("/");
    peer.join();

    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(third);
    CHECK(first->body() == "ok");
    CHECK(second->body() == "ok");
    CHECK(reused);
    CHECK(closed);
    CHECK(third->version() == http_version::http_1_0);
    CHECK(third->body() == "last");
}

TEST_CASE("HTTP server binds localhost on Windows", "[http-backend]") {
    using namespace rainy::networking::http;

    server service;
    service.get("/", [](const request &) { return response{}.body("ok"); });
    REQUIRE_FALSE(service.bind({"localhost", 0}));
    const auto port = service.local_address().port;
    REQUIRE(port != 0);
    rainy::foundation::concurrency::thread worker([&] { service.serve(); });

    char digits[5];
    const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
    rainy::core::text::string base = "http://localhost:";
    base.append(digits, static_cast<std::size_t>(converted.ptr - digits));
    client_options options;
    options.timeout = std::chrono::milliseconds{1200};
    client agent(view(base), options);
    const auto reply = agent.get("/");
    service.stop();
    worker.join();

    REQUIRE(reply);
    CHECK(reply->body() == "ok");
}

TEST_CASE("HTTP server idle expiry frees a connection and concurrent handlers share one client", "[http-backend]") {
    using namespace rainy::networking::http;

    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    int entered = 0;
    server_options configuration;
    configuration.idle_timeout = std::chrono::milliseconds{200};
    running_server server(configuration);
    server.service.get("/", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        ++entered;
        changed.notify_all();
        if (!changed.wait_for(lock, std::chrono::seconds{2}, [&] { return entered >= 2; })) {
            return response{http_code::internal_server_error};
        }
        return response{}.body("concurrent");
    });
    server.start();

    rainy::foundation::io::io_context context;
    auto idle = server.connect(context);
    char byte{};
    std::error_code error;
    CHECK(idle.read_some(rainy::foundation::io::mutable_buffer{&byte, 1}, error) == 0);
    CHECK_FALSE(error);

    client agent(view(server.url()));
    result left{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread other(rainy::foundation::concurrency::thread::policy::auto_join,
                                                 [&] { left = agent.get("/"); });
    const auto right = agent.get("/");
    other.join();
    REQUIRE(left);
    REQUIRE(right);
    CHECK(left->body() == "concurrent");
    CHECK(right->body() == "concurrent");
    CHECK(left->status() == http_code::ok);
    CHECK(right->status() == http_code::ok);
}

#if RAINY_HAS_OPENSSL
namespace {
    rainy::core::text::string fixture_path(rainy::core::text::string_view filename) {
        const rainy::core::text::string_view source = __FILE__;
        const auto separator = source.find_last_of("/\\");
        rainy::core::text::string path(source.substr(0, separator + 1));
        path += "fixtures/";
        path.append(filename.data(), filename.size());
        return path;
    }

    rainy::networking::http::server_tls_options tls_fixture_identity() {
        return {fixture_path("localhost-cert.pem"), fixture_path("localhost-test-key.pem")};
    }

    std::error_code tls_failure() {
        using rainy::foundation::io::net::implements::make_error_code;
        using rainy::foundation::io::net::implements::transport_error;
        return make_error_code(transport_error::tls_failure);
    }
}

TEST_CASE("HTTPS verifies identity and exchanges a chunked request", "[http-backend]") {
    using namespace rainy::networking::http;

    server_options options;
    options.tls = tls_fixture_identity();
    running_server server(options);
    server.service.get("/", [](const request &message) { return response{}.body(view(message.target().scheme())); });
    server.service.post("/", [](const request &message) { return response{}.body(view(message.body())); });
    server.start();

    client_options trusted;
    trusted.tls.ca_file = fixture_path("localhost-cert.pem");
    trusted.tls.server_name = "localhost";
    const auto secure = server.url("https");
    client agent(view(secure), trusted);
    const auto reply = agent.get("/");
    REQUIRE(reply);
    CHECK(reply->body() == "https");
    const auto posted = agent.post("/", "secure body", {}, {{"Transfer-Encoding", "chunked"}});
    REQUIRE(posted);
    CHECK(posted->body() == "secure body");

    trusted.tls.server_name = "wrong.example";
    client wrong_name(view(secure), trusted);
    CHECK_FALSE(wrong_name.get("/"));

    client untrusted(view(secure));
    CHECK_FALSE(untrusted.get("/"));

    const auto plain = server.url();
    client plain_agent(view(plain));
    CHECK_FALSE(plain_agent.get("/"));
}

TEST_CASE("HTTPS client verifies certificate trust and host identity independently", "[client-tls]") {
    using namespace rainy::networking::http;

    server_options server_config;
    server_config.tls = tls_fixture_identity();
    running_server fixture(server_config);
    fixture.service.get("/", [](const request &) { return response{}.body("secure"); });
    fixture.start();

    client_options config;
    config.timeout = std::chrono::seconds{2};
    config.tls.ca_file = server_config.tls->certificate_chain_file;
    config.tls.server_name = "localhost";
    bool expect_success = true;
    SECTION("A trusted certificate matches the configured name") {
        CHECK(config.tls.verify_peer);
        CHECK(config.tls.verify_hostname);
    }
    SECTION("Without a name override a DNS certificate does not match the URL IP") {
        config.tls.server_name.clear();
        expect_success = false;
    }
    SECTION("Disabling peer verification still rejects a hostname mismatch") {
        config.tls.verify_peer = false;
        config.tls.server_name = "wrong.example";
        expect_success = false;
    }
    SECTION("Disabling hostname verification still rejects an untrusted certificate") {
        config.tls.verify_hostname = false;
        config.tls.ca_file.clear();
        expect_success = false;
    }
    SECTION("A trusted certificate is accepted with hostname verification disabled") {
        config.tls.verify_hostname = false;
        config.tls.server_name.clear();
    }
    SECTION("An unreadable CA file fails even with a matching hostname") {
        config.tls.ca_file = fixture_path("nonexistent-ca.pem");
        expect_success = false;
    }

    const auto url = fixture.url("https");
    for (const auto policy: {protocol_policy::http_1_1_only, protocol_policy::automatic}) {
        CAPTURE(static_cast<int>(policy));
        config.protocol = policy;
        client agent(view(url), config);
        const auto reply = agent.get("/");
        if (expect_success) {
            REQUIRE(reply);
            CHECK(reply->body() == "secure");
            CHECK(reply->version() == (policy == protocol_policy::automatic ? http_version::http_2 : http_version::http_1_1));
        } else {
            CHECK_FALSE(reply);
            CHECK(reply.error() == tls_failure());
        }
    }
}

TEST_CASE("HTTPS client loads an optional identity as a certificate and key pair", "[client-tls]") {
    using namespace rainy::networking::http;

    server_options server_config;
    server_config.tls = tls_fixture_identity();
    server_config.tls->ca_file = server_config.tls->certificate_chain_file;
    server_config.tls->require_client_certificate = true;
    running_server fixture(server_config);
    fixture.service.post("/echo", [](const request &message) { return response{}.body(view(message.body())); });
    fixture.start();

    client_options config;
    config.timeout = std::chrono::seconds{2};
    config.tls.ca_file = server_config.tls->certificate_chain_file;
    config.tls.server_name = "localhost";
    config.tls.client_certificate_file = server_config.tls->certificate_chain_file;
    config.tls.client_private_key_file = server_config.tls->private_key_file;
    bool expect_success = true;
    SECTION("A complete identity is sent to the peer") {
        CHECK_FALSE(config.tls.client_certificate_file.empty());
        CHECK_FALSE(config.tls.client_private_key_file.empty());
    }
    SECTION("A certificate without its key fails") {
        config.tls.client_private_key_file.clear();
        expect_success = false;
    }
    SECTION("A key without its certificate fails") {
        config.tls.client_certificate_file.clear();
        expect_success = false;
    }
    SECTION("A certificate file cannot be used as a private key") {
        config.tls.client_private_key_file = config.tls.client_certificate_file;
        expect_success = false;
    }

    const auto url = fixture.url("https");
    for (const auto policy: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
        CAPTURE(static_cast<int>(policy));
        config.protocol = policy;
        client agent(view(url), config);
        const auto reply = agent.post("/echo", "authenticated");
        if (expect_success) {
            REQUIRE(reply);
            CHECK(reply->body() == "authenticated");
            CHECK(reply->version() == (policy == protocol_policy::http_2_only ? http_version::http_2 : http_version::http_1_1));
        } else {
            CHECK_FALSE(reply);
            CHECK(reply.error() == tls_failure());
        }
    }
}

TEST_CASE("HTTPS client does not retry a failed handshake in plaintext", "[client-tls]") {
    using namespace rainy::networking::http;

    rainy::core::concurrency::atomic<unsigned> requests{0};
    server_options server_config;
    server_config.request_timeout = std::chrono::milliseconds{250};
    running_server fixture(server_config);
    fixture.service.get("/", [&](const request &) {
        requests.fetch_add(1);
        return response{}.body("plain");
    });
    fixture.start();

    client_options config;
    config.timeout = std::chrono::seconds{2};
    config.tls.ca_file = tls_fixture_identity().certificate_chain_file;
    config.tls.server_name = "localhost";
    const auto secure = fixture.url("https");
    for (const auto policy: {protocol_policy::http_1_1_only, protocol_policy::automatic}) {
        CAPTURE(static_cast<int>(policy));
        config.protocol = policy;
        client agent(view(secure), config);
        const auto reply = agent.get("/");
        CHECK_FALSE(reply);
        CHECK(reply.error() == tls_failure());
    }
    CHECK(requests.load() == 0);

    const auto plain = fixture.url();
    client cleartext(view(plain), config);
    const auto reply = cleartext.get("/");
    REQUIRE(reply);
    CHECK(reply->body() == "plain");
    CHECK(requests.load() == 1);
}
#endif

TEST_CASE("HTTP shutdown interrupts the connection when its handler exceeds the grace period", "[http-backend]") {
    using namespace rainy::networking::http;

    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool entered = false;
    bool release = false;
    bool finished = false;
    server_options configuration;
    configuration.shutdown_timeout = std::chrono::milliseconds{50};
    running_server server(configuration);
    server.service.get("/", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        entered = true;
        changed.notify_all();
        changed.wait(lock, [&] { return release; });
        finished = true;
        changed.notify_all();
        return response{};
    });
    server.start();
    client_options options;
    options.timeout = std::chrono::seconds{2};
    client agent(view(server.url()), options);
    result reply{std::make_error_code(std::errc::operation_in_progress)};
    rainy::foundation::concurrency::thread requester(rainy::foundation::concurrency::thread::policy::auto_join,
                                                     [&] { reply = agent.get("/"); });

    bool handler_started = false;
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        handler_started = changed.wait_for(lock, std::chrono::seconds{1}, [&] { return entered; });
    }
    server.service.stop();
    requester.join();

    bool handler_finished = false;
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
        changed.notify_all();
        handler_finished = changed.wait_for(lock, std::chrono::seconds{1}, [&] { return finished; });
    }
    server.worker.join();
    CHECK(handler_started);
    CHECK(handler_finished);
    CHECK_FALSE(server.serve_error);
    CHECK(reply.error() == std::errc::not_connected);
}

TEST_CASE("HTTP idle dispatch preserves buffered data after discarding an unread body", "[http-backend][reactor]") {
    using namespace rainy::networking::http;
    server_options options;
    options.idle_timeout = std::chrono::seconds{2};
    running_server server(options);
    server.service.post("/first", [](const request &) { return response::ok("one"); });
    server.service.get("/second", [](const request &) { return response::ok("two"); });
    server.start();
    rainy::foundation::io::io_context context;
    auto socket = server.connect(context);
    write(socket, "POST /first HTTP/1.1\r\nHost: localhost\r\nContent-Length: 4\r\n\r\ndata"
                  "GET /second HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n");
    http1::reader reader;
    std::error_code error;
    for (auto body: {"one", "two"}) {
        const auto reply = read_head(socket, reader);
        REQUIRE(reply.status() == http_code::ok);
        CHECK(reader.body(socket, 3, error) == body);
        REQUIRE_FALSE(error);
    }
}
