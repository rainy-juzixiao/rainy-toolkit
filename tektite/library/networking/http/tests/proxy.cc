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
#include <rainy/core/system.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/frame.hpp>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::foundation::io::net::implements::after;
    using rainy::foundation::io::net::implements::deadline_listener;
    using rainy::foundation::io::net::implements::deadline_stream;
    using rainy::foundation::io::net::implements::transport_address;

    constexpr auto peer_timeout = std::chrono::seconds{5};

    bool write(deadline_stream &wire, string_view bytes) {
        std::error_code error;
        return rainy::foundation::io::write(wire, rainy::foundation::io::const_buffer{bytes.data(), bytes.size()}, error) ==
                   bytes.size() &&
               !error;
    }

    bool read(deadline_stream &wire, char *data, std::size_t size) {
        while (size != 0) {
            std::error_code error;
            const auto n = wire.read_some({data, size}, error);
            if (error || n == 0) {
                return false;
            }
            data += n;
            size -= n;
        }
        return true;
    }

    bool read_equals(deadline_stream &wire, string_view expected) {
        string actual(expected.size(), '\0');
        return read(wire, actual.data(), actual.size()) && string_view{actual} == expected;
    }

    string read_head(http1::connection &wire) {
        std::error_code error;
        return wire.input.head(wire, error, 65536);
    }

    class peer {
    public:
        peer() {
            REQUIRE_FALSE(listener_.bind({"127.0.0.1", 0}, address_));
            REQUIRE(address_.port != 0);
        }
        ~peer() {
            stopping_.store(true);
            if (worker_.joinable()) {
                worker_.join();
            }
        }
        std::error_code accept(http1::connection &socket) {
            const auto limit = after(peer_timeout);
            socket.set_deadline(limit);
            return listener_.accept(socket, stopping_, limit);
        }
        template <typename Handler>
        void start(Handler handler, unsigned connections = 1) {
            worker_.start([this, handler = rainy::utility::move(handler), connections]() mutable {
                for (unsigned i = 0; i < connections; ++i) {
                    http1::connection socket;
                    if (accept(socket) || !handler(socket, i)) {
                        return;
                    }
                }
                passed_ = true;
            });
        }
        void verify() {
            worker_.join();
            CHECK(passed_);
        }
        string url(string_view scheme = "http") const {
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), address_.port);
            string value(scheme);
            value += "://127.0.0.1:";
            value.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return value;
        }
        client_options config(proxy_kind kind = proxy_kind::http) const {
            client_options options;
            options.timeout = std::chrono::seconds{3};
            proxy_options proxy;
            proxy.host = address_.host;
            proxy.port = address_.port;
            proxy.kind = kind;
            options.proxy = rainy::utility::move(proxy);
            return options;
        }

    private:
        deadline_listener listener_;
        transport_address address_;
        rainy::core::concurrency::atomic<bool> stopping_{false};
        rainy::foundation::concurrency::thread worker_;
        bool passed_{false};
    };

    constexpr string_view ok{"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"};
    constexpr string_view established{"HTTP/1.1 200 Connection Established\r\n\r\n"};
    constexpr string_view auth{"Proxy-Authorization: Basic dXNlcjpwYXNz\r\n"};

    bool sees_origin(string_view head, string_view start) {
        return head.starts_with(start) && head.find("Proxy-Authorization") == string_view::npos &&
               head.find("pRoXy-AuThOrIzAtIoN") == string_view::npos;
    }

    struct environment {
        explicit environment(const char *key) : key_(key), saved_(rainy::core::system::get_environment(key)) {
        }
        ~environment() {
            set(saved_ ? saved_->c_str() : nullptr);
        }
        bool set(const char *value) const {
            return value ? rainy::core::system::set_environment(key_, value) : rainy::core::system::remove_environment(key_);
        }

    private:
        const char *key_;
        rainy::core::container::optional<string> saved_;
    };
}

TEST_CASE("HTTP forward proxies receive absolute requests and reuse the origin connection", "[proxy]") {
    peer proxy;
    auto options = proxy.config();
    options.proxy->username = "user";
    options.proxy->password = "pass";
    proxy.start(
        [](http1::connection &wire, unsigned connection) {
            if (connection == 1) {
                return read_head(wire).starts_with("GET http://origin.test/new HTTP/1.1\r\n") && write(wire, ok);
            }
            const auto first = read_head(wire);
            if (!first.starts_with("GET http://origin.test/a?q=1 HTTP/1.1\r\n") ||
                first.find("Host: origin.test\r\n") == string::npos || first.find(auth) == string::npos ||
                first.find("untrusted") != string::npos || !write(wire, ok)) {
                return false;
            }
            const auto next = read_head(wire);
            if (!next.starts_with("GET http://origin.test/b HTTP/1.1\r\n") || !write(wire, ok)) {
                return false;
            }
            char discarded{};
            std::error_code error;
            return wire.read_some({&discarded, 1}, error) == 0 && error != std::errc::timed_out;
        },
        2);
    client agent("http://origin.test", options);
    string received;
    request message("GET", request_target{}.path("/a").query("q=1"));
    message.headers({{"pRoXy-AuThOrIzAtIoN", "untrusted"}});
    const auto first = agent.send(message, [&](string_view bytes) -> std::error_code {
        received.append(bytes.data(), bytes.size());
        return {};
    });
    REQUIRE(first);
    CHECK(received == "ok");
    REQUIRE(agent.get("/b"));
    agent.close_idle_connections();
    REQUIRE(agent.get("/new"));
    proxy.verify();
}

TEST_CASE("HTTP CONNECT reads exactly the proxy response and keeps credentials outside the origin request", "[proxy]") {
    peer proxy;
    auto options = proxy.config();
    options.proxy->force_tunnel = true;
    options.proxy->username = "user";
    options.proxy->password = "pass";
    proxy.start([](http1::connection &wire, unsigned) {
        const auto head = read_head(wire);
        if (!head.starts_with("CONNECT [::1]:8080 HTTP/1.1\r\nHost: [::1]:8080\r\n") || head.find(auth) == string::npos ||
            head.find("X-Origin") != string::npos ||
            !write(wire, "HTTP/1.1 200 Connection Established\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok")) {
            return false;
        }
        const auto origin = read_head(wire);
        return sees_origin(origin, "GET /probe HTTP/1.1\r\n") && origin.find("X-Origin: yes") != string::npos;
    });
    client agent("http://[::1]:8080", options);
    const auto reply = agent.get("/probe", {{"Proxy-Authorization", "untrusted"}, {"X-Origin", "yes"}});
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    proxy.verify();
}

TEST_CASE("HTTP CONNECT maps proxy rejection, malformed replies and deadline expiry", "[proxy]") {
    string_view reply;
    auto expected = std::errc::protocol_error;
    SECTION("authentication required") {
        reply = "HTTP/1.1 407 Proxy Authentication Required\r\n\r\n";
        expected = std::errc::permission_denied;
    }
    SECTION("forbidden") {
        reply = "HTTP/1.1 403 Forbidden\r\n\r\n";
    }
    SECTION("bad gateway") {
        reply = "HTTP/1.1 502 Bad Gateway\r\n\r\n";
    }
    SECTION("unexpected success code") {
        reply = "HTTP/1.1 201 Created\r\n\r\n";
    }
    SECTION("malformed") {
        reply = "not HTTP\r\n\r\n";
    }
    SECTION("incomplete reply") {
        reply = "HTTP/1.1 200 OK\r\n";
    }
    SECTION("silent proxy") {
        expected = std::errc::timed_out;
    }

    peer proxy;
    proxy.start([&](http1::connection &wire, unsigned) {
        if (!read_head(wire).starts_with("CONNECT origin.test:443 ")) {
            return false;
        }
        if (!reply.empty()) {
            return write(wire, reply);
        }
        char unexpected{};
        std::error_code error;
        return wire.read_some({&unexpected, 1}, error) == 0 && error != std::errc::timed_out;
    });
    auto options = proxy.config();
    options.timeout = std::chrono::milliseconds{500};
    client agent("https://origin.test", options);
    CHECK(agent.get("/").error() == expected);
    proxy.verify();
}

TEST_CASE("SOCKS5 sends literal addresses or forwards the domain and negotiates credentials", "[proxy]") {
    string_view url = "http://origin.test:8080";
    string_view address = {"\x03\x0borigin.test", 13};
    bool credentials = false;
    bool authenticate = false;
    SECTION("domain name") {
    }
    SECTION("IPv4") {
        url = "http://192.0.2.5:8080";
        address = {"\x01\xc0\x00\x02\x05", 5};
    }
    SECTION("IPv6") {
        url = "http://[2001:db8::1]:8080";
        address = {"\x04\x20\x01\x0d\xb8\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01", 17};
    }
    SECTION("username and password") {
        credentials = authenticate = true;
    }
    SECTION("the proxy can choose no authentication") {
        credentials = true;
    }

    peer proxy;
    const auto options = [&] {
        auto configured = proxy.config(proxy_kind::socks5);
        if (credentials) {
            configured.proxy->username = "user";
            configured.proxy->password = "pass";
        }
        return configured;
    }();
    proxy.start([&](http1::connection &wire, unsigned) {
        if (!read_equals(wire, credentials ? string_view{"\x05\x02\x02\x00", 4} : string_view{"\x05\x01\x00", 3}) ||
            !write(wire, authenticate ? string_view{"\x05\x02", 2} : string_view{"\x05\x00", 2})) {
            return false;
        }
        if (authenticate && (!read_equals(wire, {"\x01\x04user\x04pass", 11}) || !write(wire, {"\x01\x00", 2}))) {
            return false;
        }
        if (!read_equals(wire, {"\x05\x01\x00", 3}) || !read_equals(wire, address) || !read_equals(wire, {"\x1f\x90", 2})) {
            return false;
        }
        string response{"\x05\x00\x00\x03\x03"
                        "abc"
                        "\x00\x00",
                        10};
        response.append(ok.data(), ok.size());
        return write(wire, response) && sees_origin(read_head(wire), "GET / HTTP/1.1\r\n");
    });
    client agent(url, options);
    const auto reply = agent.get("/", {{"Proxy-Authorization", "untrusted"}});
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    proxy.verify();
}

TEST_CASE("SOCKS5 maps negotiation failures and CONNECT reply codes", "[proxy]") {
    char code{};
    auto expected = std::errc::permission_denied;
    bool reject_method = false;
    bool reject_auth = false;
    SECTION("no acceptable method") {
        reject_method = true;
    }
    SECTION("credentials rejected") {
        reject_auth = true;
    }
    SECTION("ruleset denied") {
        code = 2;
    }
    SECTION("network unreachable") {
        code = 3;
        expected = std::errc::host_unreachable;
    }
    SECTION("host unreachable") {
        code = 4;
        expected = std::errc::host_unreachable;
    }
    SECTION("connection refused") {
        code = 5;
        expected = std::errc::connection_refused;
    }
    SECTION("TTL expired") {
        code = 6;
        expected = std::errc::timed_out;
    }
    SECTION("command unsupported") {
        code = 7;
        expected = std::errc::operation_not_supported;
    }

    peer proxy;
    proxy.start([&](http1::connection &wire, unsigned) {
        if (!read_equals(wire, reject_auth ? string_view{"\x05\x02\x02\x00", 4} : string_view{"\x05\x01\x00", 3})) {
            return false;
        }
        if (reject_method) {
            return write(wire, {"\x05\xff", 2});
        }
        if (reject_auth) {
            return write(wire, {"\x05\x02", 2}) && read_equals(wire, {"\x01\x04user\x04pass", 11}) && write(wire, {"\x01\x01", 2});
        }
        if (!write(wire, {"\x05\x00", 2}) || !read_equals(wire, {"\x05\x01\x00\x01\xc0\x00\x02\x05\x00\x50", 10})) {
            return false;
        }
        char answer[]{5, code, 0, 1, 0, 0, 0, 0, 0, 0};
        return write(wire, {answer, sizeof(answer)});
    });
    auto options = proxy.config(proxy_kind::socks5);
    if (reject_auth) {
        options.proxy->username = "user";
        options.proxy->password = "pass";
    }
    client agent("http://192.0.2.5", options);
    CHECK(agent.get("/").error() == expected);
    proxy.verify();
}

TEST_CASE("Environment proxies are resolved by scheme and snapshotted at construction", "[proxy]") {
    environment http("HTTP_PROXY");
    environment https("HTTPS_PROXY");
    environment all("ALL_PROXY");
    environment no_proxy("NO_PROXY");
    REQUIRE(http.set(""));
    REQUIRE(https.set(""));
    REQUIRE(all.set(""));
    REQUIRE(no_proxy.set(""));

    peer proxy;
    peer unused;
    bool tls = false;
    bool authenticated = false;
    bool explicit_route = false;
    SECTION("HTTP_PROXY") {
        REQUIRE(http.set(proxy.url().c_str()));
    }
    SECTION("HTTPS_PROXY") {
        tls = true;
        REQUIRE(https.set(proxy.url().c_str()));
    }
    SECTION("ALL_PROXY with URL credentials") {
        authenticated = true;
        auto endpoint = proxy.url();
        endpoint.insert(7, "us%65r:p%61s%73@");
        REQUIRE(all.set(endpoint.c_str()));
    }
    SECTION("explicit routing takes precedence") {
        explicit_route = true;
        REQUIRE(http.set(unused.url().c_str()));
    }
    auto options = proxy.config();
    if (!explicit_route) {
        options.proxy->host.clear();
        options.proxy->port = 0;
    }
    options.proxy->use_environment = true;
    client agent(tls ? "https://origin.test" : "http://origin.test", options);

    REQUIRE(http.set(""));
    REQUIRE(https.set(""));
    REQUIRE(all.set(""));
    REQUIRE(no_proxy.set("*"));
    proxy.start([tls, authenticated](http1::connection &wire, unsigned) {
        const auto head = read_head(wire);
        return head.starts_with(tls ? "CONNECT origin.test:443 HTTP/1.1\r\n" : "GET http://origin.test/ HTTP/1.1\r\n") &&
               (head.find(auth) != string::npos) == authenticated &&
               write(wire, tls ? "HTTP/1.1 407 Proxy Authentication Required\r\n\r\n" : ok);
    });
    const auto reply = agent.get("/");
    if (tls) {
        CHECK(reply.error() == std::errc::permission_denied);
    } else {
        REQUIRE(reply);
        CHECK(reply->body() == "ok");
    }
    proxy.verify();
}

TEST_CASE("An environment SOCKS5 URL sends the origin domain to the proxy", "[proxy]") {
    environment http("HTTP_PROXY");
    environment no_proxy("NO_PROXY");
    peer proxy;
    REQUIRE(http.set(proxy.url("socks5h").c_str()));
    REQUIRE(no_proxy.set(""));
    proxy.start([](http1::connection &wire, unsigned) {
        return read_equals(wire, {"\x05\x01\x00", 3}) && write(wire, {"\x05\x00", 2}) &&
               read_equals(wire, {"\x05\x01\x00\x03\x0b"
                                  "origin.test"
                                  "\x00\x50",
                                  18}) &&
               write(wire, {"\x05\x00\x00\x01\x00\x00\x00\x00\x00\x00", 10}) && sees_origin(read_head(wire), "GET / HTTP/1.1\r\n") &&
               write(wire, ok);
    });
    client_options options;
    options.timeout = std::chrono::seconds{3};
    options.proxy.emplace().use_environment = true;
    const auto reply = client{"http://origin.test", options}.get("/");
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    proxy.verify();
}

TEST_CASE("Proxy bypass rules and invalid or disabled environment settings reach the origin directly", "[proxy]") {
    environment http("HTTP_PROXY");
    environment all("ALL_PROXY");
    environment no_proxy("NO_PROXY");
    peer unused;
    REQUIRE(http.set(unused.url().c_str()));
    REQUIRE(all.set(""));
    REQUIRE(no_proxy.set(""));

    peer origin;
    auto options = origin.config();
    auto target = origin.url();
    SECTION("exact host") {
        options.proxy->no_proxy.push_back("127.0.0.1");
    }
    SECTION("suffix") {
        target.replace(7, 9, "localhost");
        options.proxy->no_proxy.push_back(".localhost");
    }
    SECTION("wildcard") {
        options.proxy->no_proxy.push_back("*");
    }
    SECTION("matching port") {
        options.proxy->no_proxy.push_back(target.substr(7));
    }
    SECTION("NO_PROXY is merged with explicit configuration") {
        REQUIRE(no_proxy.set("unused.invalid, 127.0.0.1,"));
        options.proxy->use_environment = true;
    }
    SECTION("invalid environment route") {
        REQUIRE(http.set(unused.url("ftp").c_str()));
        options.proxy->host.clear();
        options.proxy->use_environment = true;
    }
    SECTION("environment disabled") {
        options.proxy->host.clear();
    }
    origin.start(
        [](http1::connection &wire, unsigned) { return sees_origin(read_head(wire), "GET /direct HTTP/1.1\r\n") && write(wire, ok); });
    client agent(target, options);
    const auto reply = agent.get("/direct", {{"Proxy-Authorization", "untrusted"}});
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    origin.verify();
}

TEST_CASE("Proxy selection is repeated after a cross-origin redirect", "[proxy]") {
    peer origin;
    peer proxy;
    origin.start(
        [](http1::connection &wire, unsigned) { return sees_origin(read_head(wire), "GET /finish HTTP/1.1\r\n") && write(wire, ok); });
    proxy.start([&](http1::connection &wire, unsigned) {
        if (read_head(wire).find(auth) == string::npos) {
            return false;
        }
        auto redirect = string{"HTTP/1.1 302 Found\r\nContent-Length: 0\r\nLocation: "} + origin.url() + "/finish\r\n\r\n";
        return write(wire, redirect);
    });
    auto options = proxy.config();
    options.proxy->username = "user";
    options.proxy->password = "pass";
    options.proxy->no_proxy.push_back("127.0.0.1");
    options.redirects = redirect_policy::always;
    const auto reply = client{"http://origin.test", options}.get("/start");
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    proxy.verify();
    origin.verify();
}

TEST_CASE("HTTP CONNECT keeps tunnels scoped to their origin across a redirect", "[proxy]") {
    peer proxy;
    proxy.start([&](http1::connection &first, unsigned) {
        if (!read_head(first).starts_with("CONNECT first.test:80 ") || !write(first, established) ||
            !sees_origin(read_head(first), "GET /start HTTP/1.1\r\n") ||
            !write(first, "HTTP/1.1 302 Found\r\nContent-Length: 0\r\nLocation: http://second.test/finish\r\n\r\n")) {
            return false;
        }
        http1::connection second;
        return !proxy.accept(second) && read_head(second).starts_with("CONNECT second.test:80 ") && write(second, established) &&
               sees_origin(read_head(second), "GET /finish HTTP/1.1\r\n") && write(second, ok);
    });
    auto options = proxy.config();
    options.proxy->force_tunnel = true;
    options.redirects = redirect_policy::always;
    const auto reply = client{"http://first.test", options}.get("/start");
    REQUIRE(reply);
    CHECK(reply->body() == "ok");
    proxy.verify();
}

TEST_CASE("A cleartext HTTP/2 request rejects either proxy transport", "[proxy]") {
    for (const auto kind: {proxy_kind::http, proxy_kind::socks5}) {
        peer proxy;
        auto options = proxy.config(kind);
        options.protocol = protocol_policy::http_2_only;
        CHECK(client("http://origin.test", options).get("/").error() == std::errc::protocol_not_supported);
    }
}

TEST_CASE("HTTP proxies carry streaming uploads and incremental responses", "[proxy]") {
    bool tunnel = false;
    SECTION("CONNECT") {
        tunnel = true;
    }
    SECTION("forward request") {
    }
    constexpr std::size_t upload_size = 8u * 1024u * 1024u;
    peer proxy;
    proxy.start([&](http1::connection &wire, unsigned) {
        if (tunnel && (!read_head(wire).starts_with("CONNECT origin.test:80 ") || !write(wire, established))) {
            return false;
        }
        const auto head = read_head(wire);
        if (!head.starts_with(tunnel ? "POST /body HTTP/1.1\r\n" : "POST http://origin.test/body HTTP/1.1\r\n") ||
            head.find("Transfer-Encoding: chunked\r\n") == string::npos) {
            return false;
        }
        std::error_code error;
        std::size_t remaining = upload_size;
        for (;;) {
            const auto line = wire.input.line(wire, error);
            std::size_t count{};
            if (error || !http1::parse_chunk_size(line, count) || count > remaining) {
                return false;
            }
            if (count == 0) {
                break;
            }
            if (wire.input.body(wire, count, error).size() != count || error || !wire.input.line(wire, error).empty() || error) {
                return false;
            }
            remaining -= count;
        }
        return remaining == 0 && wire.input.line(wire, error).empty() && !error &&
               write(wire, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nab\r\n2\r\ncd\r\n0\r\n\r\n");
    });
    auto options = proxy.config();
    options.proxy->force_tunnel = tunnel;
    client agent("http://origin.test", options);
    request outgoing("POST", request_target{}.path("/body"));
    outgoing.source([remaining = upload_size](string &bytes, std::size_t maximum) mutable -> std::error_code {
        if (maximum > 4096) {
            maximum = 4096;
        }
        const auto count = remaining < maximum ? remaining : maximum;
        bytes.resize(count, 'x');
        remaining -= count;
        return {};
    });
    string received;
    unsigned chunks = 0;
    const auto reply = agent.send(outgoing, [&](string_view bytes) -> std::error_code {
        received.append(bytes.data(), bytes.size());
        ++chunks;
        return {};
    });
    CAPTURE(reply.error().message());
    REQUIRE(reply);
    CHECK(received == "abcd");
    CHECK(chunks >= 2);
    CHECK(reply->body().empty());
    proxy.verify();
}

#if RAINY_HAS_OPENSSL
TEST_CASE("TLS ALPN without an overlapping protocol completes with no selection", "[proxy][tls-alpn]") {
    const string_view source{__FILE__};
    const auto directory = string{source.substr(0, source.find_last_of("/\\") + 1)} + "fixtures/";
    const auto certificate = directory + "localhost-cert.pem";
    const auto key = directory + "localhost-test-key.pem";
    rainy::foundation::io::net::ssl::context server_tls(rainy::foundation::io::net::ssl::method::tls_server);
    REQUIRE_FALSE(rainy::foundation::io::net::implements::load_tls_identity(server_tls, certificate, key, true));
    server_tls.set_alpn_protos({"http/1.1"});
    rainy::foundation::io::net::ssl::context client_tls(rainy::foundation::io::net::ssl::method::tls_client);
    client_tls.set_alpn_protos({"h2"});

    deadline_listener listener;
    transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    rainy::core::concurrency::atomic<bool> stopping{false};
    std::error_code server_error;
    bool server_negotiated_none = false;
    rainy::foundation::concurrency::thread worker;
    worker.start([&] {
        deadline_stream server;
        server.set_deadline(after(peer_timeout));
        server_error = listener.accept(server, stopping, after(peer_timeout));
        if (!server_error) {
            server_error = server.handshake(server_tls, {}, false, {});
        }
        if (!server_error) {
            server_negotiated_none = server.negotiated_protocol().empty();
        }
    });

    deadline_stream client;
    client.set_deadline(after(peer_timeout));
    const auto connect_error = client.connect(address.host, address.port);
    if (connect_error) {
        stopping.store(true);
    }
    const auto client_error = connect_error ? connect_error : client.handshake(client_tls, "localhost", false, {});
    const bool client_negotiated_none = !client_error && client.negotiated_protocol().empty();
    worker.join();
    CHECK_FALSE(connect_error);
    CHECK_FALSE(client_error);
    CHECK(client_negotiated_none);
    CHECK_FALSE(server_error);
    CHECK(server_negotiated_none);
}

TEST_CASE("HTTP CONNECT carries TLS to the origin and preserves HTTP ALPN policy", "[proxy]") {
    bool h2 = false;
    bool mismatch = false;
    auto protocol = protocol_policy::automatic;
    SECTION("HTTP/1.1") {
        protocol = protocol_policy::http_1_1_only;
    }
    SECTION("automatic HTTP/1.1 fallback") {
    }
    SECTION("automatic HTTP/2") {
        h2 = true;
    }
    SECTION("HTTP/2 required and available") {
        h2 = true;
        protocol = protocol_policy::http_2_only;
    }
    SECTION("HTTP/2 required but absent") {
        mismatch = true;
        protocol = protocol_policy::http_2_only;
    }
    const string_view source{__FILE__};
    const auto directory = string{source.substr(0, source.find_last_of("/\\") + 1)} + "fixtures/";
    const auto certificate = directory + "localhost-cert.pem";
    const auto key = directory + "localhost-test-key.pem";
    rainy::foundation::io::net::ssl::context tls(rainy::foundation::io::net::ssl::method::tls_server);
    REQUIRE_FALSE(rainy::foundation::io::net::implements::load_tls_identity(tls, certificate, key, true));
    tls.set_alpn_protos({h2 ? "h2" : "http/1.1"});

    peer proxy;
    std::error_code server_handshake_failure;
    proxy.start([&](http1::connection &wire, unsigned) {
        const auto connect = read_head(wire);
        if (!connect.starts_with("CONNECT localhost:443 HTTP/1.1\r\n") || connect.find(auth) == string::npos ||
            !write(wire, established)) {
            return false;
        }
        const auto handshake = wire.handshake(tls, {}, false, {});
        if (mismatch) {
            if (handshake) {
                // The h2-only client rejects a completed handshake with no
                // ALPN protocol selected and closes the socket. This peer can
                // lose the race and observe that close as an aborted
                // handshake; the client's protocol_not_supported result below
                // is the actual rejection check.
                server_handshake_failure = handshake;
                return true;
            }
            return wire.negotiated_protocol().empty();
        }
        if (handshake) {
            return false;
        }
        if (!h2) {
            return sees_origin(read_head(wire), "GET / HTTP/1.1\r\n") && write(wire, ok);
        }
        using namespace rainy::networking::http::http2;
        if (!read_equals(wire, connection_preface) || !write(wire, encode_frame(frame_type::settings, 0, 0, {}))) {
            return false;
        }
        frame_header frame{};
        char raw[9];
        while (read(wire, raw, sizeof(raw)) && decode_frame_header({raw, sizeof(raw)}, frame)) {
            string payload(frame.length, '\0');
            if (!read(wire, payload.data(), payload.size())) {
                return false;
            }
            if (frame.type == frame_type::settings && !(frame.flags & ack)) {
                if (!write(wire, encode_frame(frame_type::settings, ack, 0, {}))) {
                    return false;
                }
            } else if (frame.type == frame_type::headers) {
                return write(wire, encode_frame(frame_type::headers, end_headers, frame.stream_id, {"\x88", 1})) &&
                       write(wire, encode_frame(frame_type::data, end_stream, frame.stream_id, "ok"));
            }
        }
        return false;
    });
    auto options = proxy.config();
    options.protocol = protocol;
    options.tls.ca_file = certificate;
    options.proxy->username = "user";
    options.proxy->password = "pass";
    client agent("https://localhost", options);
    const auto reply = agent.get("/", {{"Proxy-Authorization", "untrusted"}});
    if (mismatch) {
        CHECK(reply.error() == std::errc::protocol_not_supported);
    } else {
        REQUIRE(reply);
        CHECK(reply->version() == (h2 ? http_version::http_2 : http_version::http_1_1));
        CHECK(reply->body() == "ok");
    }
    proxy.verify();
    if (mismatch) {
        CHECK((!server_handshake_failure ||
               server_handshake_failure == rainy::foundation::io::net::implements::make_error_code(
                                               rainy::foundation::io::net::implements::transport_error::tls_failure)));
    }
}
#endif
