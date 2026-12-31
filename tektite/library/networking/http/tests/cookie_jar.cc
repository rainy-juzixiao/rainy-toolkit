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
#include <rainy/core/platform.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/cookie_jar.hpp>
#include <rainy/networking/http/server.hpp>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;

    rain_fn make_target(const string_view scheme, const string_view host, const string_view path) -> request_target {
        request_target result;
        result.scheme(scheme).host(host).path(path);
        return result;
    }

    rain_fn view_of(const string &value) noexcept -> string_view {
        return string_view(value);
    }

    rain_fn contains(const string &value, const string_view needle) noexcept -> bool {
        return view_of(value).find(needle) != string_view::npos;
    }

    rain_fn append_number(string &text, const std::size_t value) -> void {
        char digits[24];
        const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), value);
        text.append(digits, static_cast<std::size_t>(converted.ptr - digits));
    }

    struct local_server {
        explicit local_server(server_options options = {}) : service(rainy::utility::move(options)) {
        }

        rain_fn start() -> void {
            REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
            port = service.local_address().port;
            REQUIRE(port != 0);
            worker.start([this] { service.serve(); });
            started = true;
        }

        rain_fn url(const string_view scheme = "http", const string_view host = "127.0.0.1") const -> string {
            char digits[8];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            string result(scheme);
            result += "://";
            result += host;
            result += ':';
            result.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return result;
        }

        ~local_server() {
            if (started) {
                service.stop();
                worker.join();
            }
        }

        server service;
        rainy::foundation::concurrency::thread worker;
        std::uint16_t port{0};
        bool started{false};
    };

    rain_fn install_cookie_routes(server &service) -> void {
        service.get("/set", [](const request &) {
            response reply{http_code::ok};
            reply.set_cookie("first", "one", "Path=/; Expires=Wed, 21 Oct 2099 07:28:00 GMT")
                .set_cookie("second", "two", "Path=/")
                .set_cookie("third", "three", "Path=/; Expires=Wed, 21 Oct 2099 07:28:00 GMT");
            reply.body("set");
            return reply;
        });
        service.get("/secure", [](const request &) {
            response reply{http_code::ok};
            reply.set_cookie("secure", "yes", "Secure; Path=/").set_cookie("plain", "ok", "Path=/");
            reply.body("secure");
            return reply;
        });
        service.get("/echo", [](const request &req) { return response::ok(string(req.header("Cookie"))); });
    }

    rain_fn echo_headers(const request &req) -> response {
        string body = "cookie=";
        body += req.header("Cookie");
        body += "|auth=";
        body += req.header("Authorization");
        return response::ok(view_of(body));
    }

#if RAINY_HAS_OPENSSL
    rain_fn fixture_path(const string_view name) -> string {
        const string_view source = __FILE__;
        string path(source.substr(0, source.find_last_of("/\\") + 1));
        path.append(name.data(), name.size());
        return path;
    }
#endif
}

TEST_CASE("Cookie jar matches host-only paths, updates, and deletions", "[cookie-jar]") {
    cookie_jar jar;
    const auto origin = make_target("http", "example.com", "/a/b/c");
    REQUIRE(jar.store(origin, "session=abc; Path=/a"));
    CHECK(jar.size() == 1);
    CHECK(jar.header(make_target("http", "example.com", "/a")) == "session=abc");
    CHECK(jar.header(make_target("http", "example.com", "/a/b")) == "session=abc");
    CHECK(jar.header(make_target("http", "example.com", "/ab")).empty());
    CHECK(jar.header(make_target("http", "example.com", "/A/b")).empty());
    CHECK(jar.header(make_target("http", "other.example.com", "/a/b")).empty());

    REQUIRE(jar.store(make_target("http", "example.com", "/dir/page"), "default=1"));
    CHECK(jar.header(make_target("http", "example.com", "/dir/other")) == "default=1");
    CHECK(jar.header(make_target("http", "example.com", "/directory")).empty());
    CHECK(jar.header(make_target("http", "example.com", "/other")).empty());

    REQUIRE(jar.store(origin, "id=root; Path=/"));
    REQUIRE(jar.store(origin, "id=sub; Path=/sub"));
    CHECK(jar.size() == 4);
    CHECK(jar.header(make_target("http", "example.com", "/sub/x")) == "id=sub; id=root");
    CHECK(jar.header(make_target("http", "example.com", "/")) == "id=root");

    REQUIRE(jar.store(origin, "id=sub2; Path=/sub"));
    CHECK(jar.size() == 4);
    CHECK(jar.header(make_target("http", "example.com", "/sub/x")) == "id=sub2; id=root");

    REQUIRE(jar.store(origin, "id=; Path=/sub; Max-Age=0"));
    CHECK(jar.size() == 3);
    CHECK(jar.header(make_target("http", "example.com", "/sub/x")) == "id=root");
    CHECK(jar.header(make_target("http", "example.com", "/")).find("id=") != string_view::npos);
}

TEST_CASE("Cookie updates preserve creation order and bound derived paths", "[cookie-jar]") {
    cookie_jar jar;
    const auto origin = make_target("https", "Portal.Example.com", "/inbox/items/123");
    REQUIRE(jar.store(origin, "first=1; Domain=.portal.example.com"));
    REQUIRE(jar.store(origin, "second=2; Path=/inbox/items"));
    const auto saved = jar.header(origin);
    REQUIRE(jar.store(origin, "first=3; Path=/inbox/items; Expires=Fri, 31 Dec 9999 23:59:59 GMT"));
    CHECK(saved == "first=1; second=2");
    CHECK(jar.header(make_target("https", "portal.example.com", "/inbox/items")) == "first=3; second=2");
    CHECK(jar.header(make_target("https", "portal.example.com", "/inbox/items-old")).empty());
    REQUIRE(jar.store(origin, "first=; Expires=Mon, 01 Jan 1601 00:00:00 GMT"));
    CHECK(jar.header(origin) == "second=2");

    string path = "/";
    path.append(1024, 'a');
    path += "/file";
    const auto deep = make_target("https", "portal.example.com", path);
    CHECK_FALSE(jar.store(deep, "deep=1"));
    REQUIRE(jar.store(deep, "root=1; Path=/"));
    CHECK(jar.header(deep) == "root=1");

    string host;
    host.append(256, 'x');
    CHECK_FALSE(jar.store(make_target("https", host, "/"), "oversize=1"));
}

TEST_CASE("Cookie state moves with the client and remains private", "[cookie-jar][network]") {
    local_server host;
    install_cookie_routes(host.service);
    host.start();

    client_options options;
    options.enable_cookies = true;
    options.timeout = std::chrono::seconds{3};
    client original(host.url(), options);
    client other(host.url(), options);
    REQUIRE(original.get("/set"));
    client moved(rainy::utility::move(original));
    original.clear_cookies();
    const auto isolated = other.get("/echo");
    REQUIRE(isolated);
    CHECK(isolated->body().empty());
    const auto reply = moved.get("/echo?mode=move");
    REQUIRE(reply);
    CHECK(reply->body() == "first=one; second=two; third=three");
}

TEST_CASE("Cookie jar rejects domain spoofing and does not extend to subdomains", "[cookie-jar]") {
    cookie_jar jar;
    const auto example = make_target("https", "Example.COM", "/dir/page");
    CHECK_FALSE(jar.store(example, "a=1; Domain=sub.example.com"));
    CHECK_FALSE(jar.store(example, "a=1; Domain=com"));
    CHECK_FALSE(jar.store(example, "a=1; Domain=evil-example.com"));
    CHECK_FALSE(jar.store(example, "a=1; Domain=example.com.evil.com"));
    CHECK_FALSE(jar.store(example, "a=1; Domain=example.com."));
    CHECK_FALSE(jar.store(example, "a=1; Domain=..example.com"));
    CHECK_FALSE(jar.store(example, "a=1; Domain=exa mple.com"));
    CHECK(jar.size() == 0);

    REQUIRE(jar.store(example, "a=1; Domain=example.com; Path=/"));
    REQUIRE(jar.store(example, "b=3; Domain=.example.com; Path=/"));
    REQUIRE(jar.store(example, "c=4; Domain=EXAMPLE.COM; Path=/"));
    CHECK(jar.header(make_target("https", "EXAMPLE.com", "/x")) == "a=1; b=3; c=4");
    CHECK(jar.header(make_target("http", "example.com", "/x")) == "a=1; b=3; c=4");
    CHECK(jar.header(make_target("https", "sub.example.com", "/x")).empty());
    CHECK(jar.header(make_target("https", "other.sub.example.com", "/x")).empty());

    REQUIRE(jar.store(make_target("https", "sub.example.com", "/"), "h=2"));
    CHECK(jar.header(make_target("https", "sub.example.com", "/")) == "h=2");
    CHECK(jar.header(make_target("https", "example.com", "/")) == "a=1; b=3; c=4");
    CHECK(jar.header(make_target("https", "other.sub.example.com", "/")).empty());

    cookie_jar ip;
    REQUIRE(ip.store(make_target("http", "127.0.0.1", "/"), "ip=1; Path=/"));
    CHECK(ip.header(make_target("http", "127.0.0.1", "/x")) == "ip=1");
    CHECK(ip.header(make_target("http", "127.0.0.2", "/x")).empty());
    CHECK_FALSE(ip.store(make_target("http", "127.0.0.1", "/"), "x=1; Domain=127.0.0.1"));
    CHECK_FALSE(ip.store(make_target("http", "127.0.0.1", "/"), "x=1; Domain=0.0.1"));
    CHECK(ip.size() == 1);

    REQUIRE(ip.store(make_target("http", "[::1]", "/"), "v6=1"));
    CHECK(ip.header(make_target("http", "::1", "/x")) == "v6=1");
    CHECK_FALSE(ip.store(make_target("http", "::1", "/"), "d=1; Domain=::1"));
    CHECK(ip.size() == 2);
}

TEST_CASE("Cookie jar applies Secure, expiry precedence, and malformed input rules", "[cookie-jar]") {
    cookie_jar jar;
    const auto http = make_target("http", "example.com", "/");
    REQUIRE(jar.store(http, "s=1; Secure; HttpOnly; SameSite=Strict; Path=/"));
    CHECK(jar.header(http).empty());
    CHECK(jar.header(make_target("https", "example.com", "/")) == "s=1");

    REQUIRE(jar.store(http, "m=old; Max-Age=0; Expires=Wed, 21 Oct 2099 07:28:00 GMT"));
    CHECK_FALSE(contains(jar.header(http), "m=old"));
    REQUIRE(jar.store(http, "m=live; Max-Age=3600; Expires=Thu, 01 Jan 1970 00:00:00 GMT"));
    CHECK(contains(jar.header(http), "m=live"));

    REQUIRE(jar.store(http, "past=1; Expires=Thu, 01 Jan 1970 00:00:00 GMT"));
    CHECK_FALSE(contains(jar.header(http), "past=1"));
    REQUIRE(jar.store(http, "future=1; Expires=Wed, 21 Oct 2099 07:28:00 GMT; Path=/"));
    CHECK(contains(jar.header(http), "future=1"));
    REQUIRE(jar.store(http, "invalid=1; Expires=not a date; Path=/"));
    CHECK(contains(jar.header(http), "invalid=1"));
    REQUIRE(jar.store(http, "fallback=1; Max-Age=nope; Expires=Thu, 01 Jan 1970 00:00:00 GMT"));
    CHECK_FALSE(contains(jar.header(http), "fallback=1"));
    REQUIRE(jar.store(http, "session=1; Max-Age=nope; Path=/"));
    CHECK(contains(jar.header(http), "session=1"));

    REQUIRE(jar.store(http, "old1=1; Expires=Sunday, 06-Nov-94 08:49:37 GMT"));
    REQUIRE(jar.store(http, "old2=1; Expires=Sun Nov  6 08:49:37 1994"));
    CHECK_FALSE(contains(jar.header(http), "old1=1"));
    CHECK_FALSE(contains(jar.header(http), "old2=1"));
    REQUIRE(jar.store(http, "bad-date=1; Expires=31 Feb 2099 00:00:00 GMT; Path=/"));
    CHECK(contains(jar.header(http), "bad-date=1"));

    REQUIRE(jar.store(http, "caps=1; PATH=/; SECURE; MAX-AGE=60"));
    CHECK(contains(jar.header(make_target("https", "example.com", "/")), "caps=1"));
    REQUIRE(jar.store(http, "token=a=b; Path=/"));
    REQUIRE(jar.store(http, "quoted=\"two\"; Path=/"));
    CHECK(contains(jar.header(http), "token=a=b"));
    CHECK(contains(jar.header(http), "quoted=two"));
    REQUIRE(jar.store(http, "empty=; Path=/"));
    CHECK(contains(jar.header(http), "empty="));

    CHECK_FALSE(jar.store(http, "=no-name"));
    CHECK_FALSE(jar.store(http, "name"));
    CHECK_FALSE(jar.store(http, "bad name=1"));
    CHECK_FALSE(jar.store(http, "bad;name=1"));
    CHECK_FALSE(jar.store(http, "x=bad\r\nInjected: 1"));
    CHECK_FALSE(jar.store(http, "x=\"unterminated"));
    CHECK_FALSE(jar.store(http, "x=bad value"));
    CHECK_FALSE(jar.store(http, "x=bad,value"));
}

TEST_CASE("Cookie jar purges expired cookies deterministically", "[cookie-jar]") {
    cookie_jar jar;
    const auto http = make_target("http", "example.com", "/");
    REQUIRE(jar.store(http, "short=1; Max-Age=1; Path=/"));
    REQUIRE(jar.store(http, "long=1; Max-Age=3600; Path=/"));
    CHECK(jar.size() == 2);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{4};
    while (jar.size() == 2 && std::chrono::steady_clock::now() < deadline) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{50});
    }
    CHECK(jar.size() == 1);
    CHECK(jar.header(http) == "long=1");
}

TEST_CASE("Cookie jar enforces entry and byte limits deterministically", "[cookie-jar]") {
    cookie_jar jar;
    const auto origin = make_target("http", "example.com", "/");
    for (std::size_t index = 0; index < 300; ++index) {
        string name = "n";
        append_number(name, index);
        string line = name;
        line += "=v";
        REQUIRE(jar.store(origin, line));
    }
    CHECK(jar.size() == 256);
    const auto value = jar.header(origin);
    CHECK_FALSE(contains(value, "n0=v"));
    CHECK_FALSE(contains(value, "n43=v"));
    CHECK(contains(value, "n44=v"));
    CHECK(contains(value, "n299=v"));

    cookie_jar small(2, 16);
    REQUIRE(small.store(origin, "a=1; Path=/"));
    REQUIRE(small.store(origin, "b=2; Path=/"));
    REQUIRE(small.store(origin, "c=3; Path=/"));
    CHECK(small.size() == 2);
    CHECK(small.header(origin) == "b=2; c=3");
    CHECK_FALSE(small.store(origin, "d=0123456789abcdef"));
    REQUIRE(small.store(origin, "d=0123456789abcde"));
    CHECK(small.header(origin) == "c=3; d=0123456789abcde");

    cookie_jar large;
    string max_value;
    max_value.append(4095, 'x');
    string max_line = "a=";
    max_line += max_value;
    REQUIRE(large.store(origin, max_line));
    string too_long = "b=";
    too_long += max_value;
    too_long.push_back('x');
    CHECK_FALSE(large.store(origin, too_long));
    CHECK(large.size() == 1);

    string huge = "h=1; Path=/";
    huge.append(50000, 'a');
    CHECK_FALSE(large.store(origin, huge));
    string long_path = "lp=1; Path=/";
    long_path.append(1500, 'p');
    REQUIRE(large.store(origin, long_path));
    CHECK(contains(large.header(make_target("http", "example.com", "/anything")), "lp=1"));

    jar.clear();
    CHECK(jar.size() == 0);
    CHECK(jar.header(origin).empty());
}

TEST_CASE("Cookie jar remains consistent under concurrent access", "[cookie-jar]") {
    const auto origin = make_target("https", "example.com", "/");
    for (int round = 0; round < 3; ++round) {
        CAPTURE(round);
        cookie_jar jar;
        constexpr std::size_t writers = 4;
        constexpr std::size_t per_writer = 150;
        rainy::core::concurrency::atomic<int> failures{0};
        rainy::core::concurrency::atomic<std::size_t> finished{0};
        rainy::core::collections::vector<rainy::foundation::concurrency::thread> workers;
        workers.reserve(writers + 2);
        for (std::size_t writer = 0; writer < writers; ++writer) {
            workers.emplace_back([&, writer] {
                for (std::size_t index = 0; index < per_writer; ++index) {
                    string name = "c";
                    append_number(name, writer);
                    name.push_back('-');
                    append_number(name, index);
                    string line = name;
                    line += "=v; Path=/";
                    if (!jar.store(origin, line)) {
                        failures.fetch_add(1);
                    }
                    if (jar.header(origin).empty()) {
                        failures.fetch_add(1);
                    }
                }
                finished.fetch_add(1);
            });
        }
        for (std::size_t reader = 0; reader < 2; ++reader) {
            workers.emplace_back([&] {
                while (finished.load() < writers) {
                    const auto count = jar.size();
                    if (count > 256) {
                        failures.fetch_add(1);
                    }
                    const auto value = jar.header(origin);
                    if (count > 0 && value.empty()) {
                        failures.fetch_add(1);
                    }
                }
            });
        }
        for (auto &worker: workers) {
            worker.join();
        }
        CHECK(failures.load() == 0);
        CHECK(jar.size() == 256);
    }
}

TEST_CASE("HTTP client cookie jar stores separate Set-Cookie fields over loopback", "[cookie-jar][network]") {
    local_server host;
    install_cookie_routes(host.service);
    host.start();
    const auto base = host.url();

    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    options.timeout = std::chrono::seconds{3};
    options.enable_cookies = true;

    client agent(base, options);
    REQUIRE(agent.get("/set"));
    const auto echoed = agent.get("/echo");
    REQUIRE(echoed);
    CHECK(echoed->body() == "first=one; second=two; third=three");

    const auto explicit_reply = agent.get("/echo", {{"Cookie", "manual=yes"}});
    REQUIRE(explicit_reply);
    CHECK(explicit_reply->body() == "manual=yes");

    const auto again = agent.get("/echo");
    REQUIRE(again);
    CHECK(again->body() == "first=one; second=two; third=three");

    agent.clear_cookies();
    const auto cleared = agent.get("/echo");
    REQUIRE(cleared);
    CHECK(cleared->body().empty());

    client_options disabled;
    disabled.protocol = protocol_policy::http_1_1_only;
    disabled.timeout = std::chrono::seconds{3};
    client off(base, disabled);
    REQUIRE(off.get("/set"));
    const auto off_echo = off.get("/echo");
    REQUIRE(off_echo);
    CHECK(off_echo->body().empty());
    const auto off_explicit = off.get("/echo", {{"Cookie", "manual=yes"}});
    REQUIRE(off_explicit);
    CHECK(off_explicit->body() == "manual=yes");

    client secure_agent(base, options);
    REQUIRE(secure_agent.get("/secure"));
    const auto secure_echo = secure_agent.get("/echo");
    REQUIRE(secure_echo);
    CHECK(secure_echo->body() == "plain=ok");
}

TEST_CASE("HTTP/2 client cookie jar consumes repeated Set-Cookie fields", "[cookie-jar][network]") {
    server_options config;
    config.protocol = protocol_policy::http_2_only;
    local_server host(config);
    install_cookie_routes(host.service);
    host.start();

    client_options options;
    options.protocol = protocol_policy::http_2_only;
    options.timeout = std::chrono::seconds{3};
    options.enable_cookies = true;

    client agent(host.url(), options);
    REQUIRE(agent.get("/set"));
    const auto echoed = agent.get("/echo");
    REQUIRE(echoed);
    CHECK(echoed->version() == http_version::http_2);
    CHECK(echoed->body() == "first=one; second=two; third=three");
}

TEST_CASE("HTTP client cookies are recomputed on each redirect hop", "[cookie-jar][network]") {
    local_server destination;
    destination.service.get("/echo", [](const request &req) { return echo_headers(req); });
    destination.start();
    const auto destination_base = destination.url();
    const auto localhost_base = destination.url("http", "localhost");

    local_server source;
    source.service.get("/redirect", [](const request &) {
        response reply{http_code::found};
        reply.header("Location", "/final").set_cookie("hop", "1", "Path=/");
        return reply;
    });
    source.service.get("/final", [](const request &req) { return echo_headers(req); });
    source.service.get("/scoped", [](const request &) {
        response reply{http_code::found};
        reply.header("Location", "/final").set_cookie("scoped", "1", "Path=/scoped");
        return reply;
    });
    source.service.get("/scoped/echo", [](const request &req) { return echo_headers(req); });
    source.service.get("/cross-port", [destination_base](const request &) {
        string location = destination_base;
        location += "/echo";
        response reply{http_code::found};
        reply.header("Location", view_of(location)).set_cookie("cross", "1", "Path=/");
        return reply;
    });
    source.service.get("/cross-host", [localhost_base](const request &) {
        string location = localhost_base;
        location += "/echo";
        response reply{http_code::found};
        reply.header("Location", view_of(location)).set_cookie("host", "1", "Path=/");
        return reply;
    });
    source.service.get("/same-auth", [](const request &) {
        response reply{http_code::found};
        reply.header("Location", "/final").set_cookie("same", "1", "Path=/");
        return reply;
    });
    source.start();
    const auto source_base = source.url();

    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    options.timeout = std::chrono::seconds{3};
    options.redirects = redirect_policy::always;
    options.enable_cookies = true;

    {
        client agent(source_base, options);
        const auto reply = agent.get("/redirect");
        REQUIRE(reply);
        CHECK(reply->status() == http_code::ok);
        CHECK(reply->body() == "cookie=hop=1|auth=");
        const auto next = agent.get("/final");
        REQUIRE(next);
        CHECK(next->body() == "cookie=hop=1|auth=");
    }

    {
        client agent(source_base, options);
        const auto reply = agent.get("/scoped");
        REQUIRE(reply);
        CHECK(reply->body() == "cookie=|auth=");
        const auto scoped = agent.get("/scoped/echo");
        REQUIRE(scoped);
        CHECK(scoped->body() == "cookie=scoped=1|auth=");
    }

    {
        client agent(source_base, options);
        const auto reply = agent.get("/cross-port", {{"Authorization", "Bearer secret"}, {"Cookie", "manual=secret"}});
        REQUIRE(reply);
        CHECK(reply->body() == "cookie=cross=1|auth=");
        CHECK_FALSE(contains(reply->body(), "manual"));
    }

    {
        client_options host_options = options;
        host_options.timeout = std::chrono::seconds{5};
        client agent(source_base, host_options);
        const auto reply = agent.get("/cross-host", {{"Authorization", "Bearer secret"}, {"Cookie", "manual=secret"}});
        REQUIRE(reply);
        CHECK(reply->body() == "cookie=|auth=");
    }

    {
        client agent(source_base, options);
        const auto reply = agent.get("/same-auth", {{"Authorization", "Bearer same"}, {"Cookie", "manual=secret"}});
        REQUIRE(reply);
        CHECK(reply->body() == "cookie=same=1|auth=Bearer same");
    }

    {
        client_options never_options = options;
        never_options.redirects = redirect_policy::never;
        client agent(source_base, never_options);
        const auto reply = agent.get("/redirect");
        REQUIRE(reply);
        CHECK(reply->status() == http_code::found);
        const auto next = agent.get("/final");
        REQUIRE(next);
        CHECK(next->body() == "cookie=hop=1|auth=");
    }
}

#if RAINY_HAS_OPENSSL
TEST_CASE("HTTP client sends Secure cookies only over TLS loopback", "[cookie-jar][network][tls]") {
    server_options config;
    config.protocol = protocol_policy::http_1_1_only;
    config.request_timeout = std::chrono::seconds{2};
    server_tls_options tls;
    tls.certificate_chain_file = fixture_path("fixtures/localhost-cert.pem");
    tls.private_key_file = fixture_path("fixtures/localhost-test-key.pem");
    config.tls = tls;

    local_server host(config);
    install_cookie_routes(host.service);
    host.start();

    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    options.timeout = std::chrono::seconds{3};
    options.enable_cookies = true;
    options.tls.ca_file = tls.certificate_chain_file;
    options.tls.server_name = "localhost";

    client agent(host.url("https"), options);
    REQUIRE(agent.get("/secure"));
    const auto echoed = agent.get("/echo");
    REQUIRE(echoed);
    CHECK(echoed->body() == "secure=yes; plain=ok");
}
#endif

#if RAINY_HAS_CXX20
TEST_CASE("HTTP async client shares its cookie jar across concurrent requests", "[cookie-jar][network][async]") {
    local_server host;
    install_cookie_routes(host.service);
    host.start();

    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    options.timeout = std::chrono::seconds{4};
    options.enable_cookies = true;

    client agent(host.url(), options);
    REQUIRE(agent.get("/set"));
    async_result pending[8];
    for (auto &item: pending) {
        item = agent.async_get("/echo");
    }
    for (auto &item: pending) {
        const auto reply = item.get();
        REQUIRE(reply);
        CHECK(reply->body() == "first=one; second=two; third=three");
    }
}
#endif
