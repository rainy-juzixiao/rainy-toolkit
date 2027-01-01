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
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/server.hpp>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;

    class fixture {
    public:
        explicit fixture(server_options options) : server_{rainy::utility::move(options)} {}
        ~fixture() {
            server_.stop();
            if (worker_.joinable()) {
                worker_.join();
            }
        }
        void start() {
            REQUIRE_FALSE(server_.bind({"127.0.0.1", 0}));
            const auto port = server_.local_address().port;
            REQUIRE(port != 0);
            char digits[5];
            const auto text = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            url = "http://127.0.0.1:";
            url.append(digits, static_cast<std::size_t>(text.ptr - digits));
            worker_.start([this] { server_.serve(); });
        }
        server server_;
        string url;

    private:
        rainy::foundation::concurrency::thread worker_;
    };

    protocol_policy protocol_for(const bool h2) {
        return h2 ? protocol_policy::http_2_only : protocol_policy::http_1_1_only;
    }

    request request_for(string_view method, string_view path, http_version version = http_version::http_1_1) {
        request_target target;
        target.path(path);
        return request(method, rainy::utility::move(target), version);
    }

    body_source repeated(std::size_t remaining, char value = 'x') {
        return [remaining, value](string &output, std::size_t maximum) mutable -> std::error_code {
            const auto block = maximum < 4096 ? maximum : 4096;
            const auto count = remaining < block ? remaining : block;
            output.resize(count, value);
            remaining -= count;
            return {};
        };
    }
}

TEST_CASE("HTTP streaming uploads and downloads stay incrementally readable", "[body-stream]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {}
    SECTION("HTTP/2") { h2 = true; }
    constexpr std::size_t byte_count = 8u * 1024u * 1024u;
    server_options config;
    config.protocol = protocol_for(h2);
    fixture service(config);
    service.server_.post("/copy", [byte_count](const request &incoming) {
        std::size_t received = 0;
        const auto read = incoming.read_body([&](string_view block) -> std::error_code {
            received += block.size();
            return {};
        });
        if (!read || received != byte_count || !incoming.body().empty()) {
            return response::error();
        }
        return response{}.source(repeated(received, 'y'));
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.timeout = std::chrono::seconds{15};
    client agent(service.url, options);
    auto upload = request_for("POST", "/copy");
    upload.source(repeated(byte_count));
    auto copy = upload;
    std::size_t received = 0;
    std::size_t notifications = 0;
    bool data_matches = true;
    const auto reply = agent.send(upload, [&](string_view block) -> std::error_code {
        for (const char value: block) {
            data_matches = data_matches && value == 'y';
        }
        received += block.size();
        ++notifications;
        return {};
    });
    CAPTURE(h2, reply.error().value(), reply.error().message());
    REQUIRE(reply);
    CHECK(reply->status() == http_code::ok);
    CHECK(reply->body().empty());
    CHECK_FALSE(reply->streaming());
    CHECK_FALSE(copy.streaming());
    CHECK(received == byte_count);
    CHECK(notifications > 1);
    CHECK(data_matches);
    CHECK(agent.send(copy).error() == std::errc::protocol_not_supported);
}

TEST_CASE("HTTP streaming sends body limits and callback errors without losing later requests", "[body-stream]") {
    bool h2 = false;
    SECTION("HTTP/1.1") {}
    SECTION("HTTP/2") { h2 = true; }
    server_options config;
    config.protocol = protocol_for(h2);
    config.max_request_body_size = 32;
    config.max_response_body_size = 20;
    rainy::core::concurrency::atomic<bool> lazy_failed{false};
    fixture service(config);
    service.server_.post("/lazy", [&](const request &incoming) {
        const auto &body = incoming.body();
        if (incoming.body_error() == std::errc::message_size) {
            lazy_failed.store(body.empty());
        }
        return response{}.body(body);
    });
    service.server_.post("/lazy-copy", [](const request &incoming) {
        const auto &body = incoming.body();
        auto copy = incoming;
        return copy.body().empty() && !copy.streaming() ? response{}.body(body) : response::error();
    });
    service.server_.get("/limited", [](const request &) { return response{}.source(repeated(21)); });
    service.server_.get("/source-error", [](const request &) {
        return response{}.source([first = true](string &output, std::size_t) mutable -> std::error_code {
            if (first) {
                first = false;
                output = "partial";
                return {};
            }
            return std::make_error_code(std::errc::permission_denied);
        });
    });
    service.server_.get("/ok", [](const request &) { return response{}.body("ok"); });
    service.start();
    client_options options;
    options.protocol = config.protocol;
    client agent(service.url, options);

    auto too_large = request_for("POST", "/lazy");
    too_large.source(repeated(33));
    const auto rejected = agent.send(too_large);
    CAPTURE(h2, rejected.error().message());
    REQUIRE(rejected);
    CHECK(rejected->status() == http_code::payload_too_large);
    CHECK(lazy_failed.load());
    const auto lazy = agent.post("/lazy-copy", "read once");
    REQUIRE(lazy);
    CHECK(lazy->body() == "read once");
    CHECK_FALSE(agent.get("/limited"));
    CHECK_FALSE(agent.get("/source-error"));
    auto interrupted = request_for("POST", "/lazy");
    interrupted.source([](string &, std::size_t) {
        return std::make_error_code(std::errc::permission_denied);
    });
    CHECK(agent.send(interrupted).error() == std::errc::permission_denied);
    auto small_options = options;
    small_options.max_response_body_size = 1;
    client small(service.url, small_options);
    CHECK(small.get("/ok").error() == std::errc::message_size);
    CHECK(small.send(request_for("GET", "/ok"), [](string_view) -> std::error_code { return {}; }).error() ==
          std::errc::message_size);
    const auto aborted = agent.send(request_for("GET", "/ok"), [](string_view) {
        return std::make_error_code(std::errc::permission_denied);
    });
    CHECK(aborted.error() == std::errc::permission_denied);
    const auto thrown = agent.send(request_for("GET", "/ok"), [](string_view) -> std::error_code {
        throw std::errc::permission_denied;
    });
    CHECK(thrown.error() == std::errc::io_error);
    const auto still_working = agent.get("/ok");
    REQUIRE(still_working);
    CHECK(still_working->body() == "ok");
}

TEST_CASE("HTTP streaming follows redirects without delivering intermediate bytes or replaying sources", "[body-stream]") {
    server_options config;
    config.protocol = protocol_policy::http_1_1_only;
    fixture service(config);
    service.server_.get("/redirect", [](const request &) {
        return response{http_code::temporary_redirect}.header("Location", "/final").source(repeated(32));
    });
    service.server_.post("/redirect", [](const request &) {
        return response{http_code::temporary_redirect}.header("Location", "/final");
    });
    service.server_.get("/final", [](const request &) { return response{}.body("final"); });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.redirects = redirect_policy::always;
    client agent(service.url, options);
    string output;
    const auto redirected = agent.send(request_for("GET", "/redirect"), [&](string_view span) -> std::error_code {
        output.append(span.data(), span.size());
        return {};
    });
    REQUIRE(redirected);
    CHECK(output == "final");
    CHECK(redirected->body().empty());

    auto request = request_for("POST", "/redirect");
    request.source(repeated(4));
    CHECK(agent.send(request).error() == std::errc::protocol_not_supported);

    auto legacy = request_for("POST", "/redirect", http_version::http_1_0);
    legacy.source(repeated(4));
    CHECK(agent.send(legacy).error() == std::errc::invalid_argument);
    auto framed = request_for("POST", "/redirect");
    framed.headers({{"Content-Length", "4"}}).source(repeated(4));
    CHECK(agent.send(framed).error() == std::errc::invalid_argument);
}

TEST_CASE("HTTP streaming uses close delimiting for 1.0 and suppresses sources for HEAD and status-only replies", "[body-stream]") {
    bool h2 = false;
    SECTION("HTTP/1.1 and HTTP/1.0") {}
    SECTION("HTTP/2") { h2 = true; }
    rainy::core::concurrency::atomic<unsigned> calls{0};
    server_options config;
    config.protocol = protocol_for(h2);
    fixture service(config);
    auto producer = [&]() -> body_source {
        return [&, done = false](string &output, std::size_t) mutable -> std::error_code {
            calls.fetch_add(1);
            if (!done) {
                done = true;
                output = "stream";
            }
            return {};
        };
    };
    service.server_.get("/data", [&](const request &) {
        return response{}.header("Content-Length", "6").source(producer());
    });
    service.server_.get("/no-content", [&](const request &) {
        return response{http_code::no_content}.header("Content-Length", "6").source(producer());
    });
    service.server_.get("/cached", [&](const request &) {
        return response{http_code::not_modified}.header("Content-Length", "6").source(producer());
    });
    service.start();

    client_options options;
    options.protocol = config.protocol;
    options.max_response_body_size = 0;
    client agent(service.url, options);
    const auto head = agent.head("/data");
    const auto empty = agent.get("/no-content");
    const auto cached = agent.get("/cached");
    REQUIRE(head);
    REQUIRE(empty);
    REQUIRE(cached);
    CHECK(head->body().empty());
    CHECK(empty->body().empty());
    CHECK(cached->body().empty());
    CHECK(calls.load() == 0);
    for (const auto &field: empty->headers()) {
        CHECK(field.name.to_lower_copy() != "content-length");
    }
    bool head_length = false;
    bool cached_length = false;
    for (const auto &field: head->headers()) {
        head_length = head_length || (field.name.to_lower_copy() == "content-length" && field.value == "6");
    }
    for (const auto &field: cached->headers()) {
        cached_length = cached_length || (field.name.to_lower_copy() == "content-length" && field.value == "6");
    }
    CHECK(head_length);
    CHECK(cached_length);

    if (h2) {
        return;
    }
    string body;
    const auto legacy = agent.send(request_for("GET", "/data", http_version::http_1_0),
                                   [&](string_view bytes) -> std::error_code {
                                       body.append(bytes.data(), bytes.size());
                                       return {};
                                   });
    REQUIRE(legacy);
    CHECK(body == "stream");
    CHECK(legacy->body().empty());
    bool connection_close = false;
    for (const auto &field: legacy->headers()) {
        CHECK(field.name != "Transfer-Encoding");
        CHECK(field.name != "Content-Length");
        connection_close = connection_close || (field.name == "Connection" && field.value == "close");
    }
    CHECK(connection_close);
}

TEST_CASE("HTTP/1 sinks receive the first bytes before the server sends the remainder", "[body-stream]") {
    using rainy::foundation::io::net::implements::after;
    using rainy::foundation::io::net::implements::deadline_listener;
    using rainy::foundation::io::net::implements::transport_address;

    string_view headers;
    string_view first = "first";
    string_view last = "second";
    SECTION("Content length") {
        headers = "HTTP/1.1 200 OK\r\nContent-Length: 11\r\n\r\n";
    }
    SECTION("Chunked") {
        headers = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
        first = "5\r\nfirst\r\n";
        last = "6\r\nsecond\r\n0\r\n\r\n";
    }
    SECTION("Close delimited") {
        headers = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n";
    }

    deadline_listener listener;
    transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    rainy::core::concurrency::atomic<bool> cancel{false};
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool first_seen = false;
    bool released = false;
    rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        http1::connection peer;
        if (listener.accept(peer, cancel, after(std::chrono::seconds{3}))) {
            return;
        }
        peer.set_deadline(after(std::chrono::seconds{4}));
        std::error_code error;
        static_cast<void>(peer.input.head(peer, error, 65536));
        if (error) {
            return;
        }
        const auto write = [&](string_view bytes) {
            return rainy::foundation::io::write(peer, rainy::foundation::io::const_buffer{bytes.data(), bytes.size()}, error)
                    == bytes.size() && !error;
        };
        if (!write(headers) || !write(first)) {
            return;
        }
        rainy::foundation::concurrency::unique_lock lock(mutex);
        released = changed.wait_for(lock, std::chrono::seconds{2}, [&] { return first_seen; });
        lock.unlock();
        if (released) {
            write(last);
        }
    });

    char digits[5];
    const auto text = rainy::core::text::to_chars(digits, digits + sizeof(digits), address.port);
    string url = "http://127.0.0.1:";
    url.append(digits, static_cast<std::size_t>(text.ptr - digits));
    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    options.timeout = std::chrono::seconds{3};
    client agent(url, options);
    string body;
    const auto reply = agent.send(request_for("GET", "/"), [&](string_view bytes) -> std::error_code {
        body.append(bytes.data(), bytes.size());
        if (body == "first") {
            rainy::foundation::concurrency::unique_lock lock(mutex);
            first_seen = true;
            changed.notify_all();
        }
        return {};
    });
    worker.join();
    REQUIRE(reply);
    CHECK(released);
    CHECK(body == "firstsecond");
    CHECK(reply->body().empty());
}

TEST_CASE("HTTP/1 streaming respects deadlines during upload and download", "[body-stream]") {
    using rainy::foundation::io::net::implements::after;
    using rainy::foundation::io::net::implements::deadline_listener;
    using rainy::foundation::io::net::implements::transport_address;

    bool upload = false;
    SECTION("Waiting for the server to read a streaming upload") { upload = true; }
    SECTION("Waiting for more chunked response bytes") {}
    deadline_listener listener;
    transport_address address;
    REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
    rainy::core::concurrency::atomic<bool> cancel{false};
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool release = false;
    rainy::foundation::concurrency::thread worker(rainy::foundation::concurrency::thread::policy::auto_join, [&] {
        http1::connection peer;
        if (listener.accept(peer, cancel, after(std::chrono::seconds{3}))) {
            return;
        }
        peer.set_deadline(after(std::chrono::seconds{3}));
        std::error_code error;
        static_cast<void>(peer.input.head(peer, error, 65536));
        if (error) {
            return;
        }
        if (!upload) {
            constexpr string_view headers = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\na\r\n";
            static_cast<void>(rainy::foundation::io::write(
                peer, rainy::foundation::io::const_buffer{headers.data(), headers.size()}, error));
        }
        rainy::foundation::concurrency::unique_lock lock(mutex);
        changed.wait_for(lock, std::chrono::seconds{2}, [&] { return release; });
    });
    char digits[5];
    const auto text = rainy::core::text::to_chars(digits, digits + sizeof(digits), address.port);
    string url = "http://127.0.0.1:";
    url.append(digits, static_cast<std::size_t>(text.ptr - digits));
    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    options.timeout = std::chrono::milliseconds{300};
    client agent(url, options);
    auto outgoing = request_for(upload ? "POST" : "GET", "/");
    if (upload) {
        outgoing.source([](string &output, std::size_t maximum) -> std::error_code {
            output.resize(maximum, 'x');
            return {};
        });
    }
    const auto reply = agent.send(outgoing, [](string_view) -> std::error_code { return {}; });
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
    }
    changed.notify_all();
    worker.join();
    CHECK(reply.error() == std::errc::timed_out);
}

TEST_CASE("HTTP/1 drains unread request bodies before reusing a connection", "[body-stream]") {
    using rainy::foundation::io::net::implements::after;
    server_options config;
    config.protocol = protocol_policy::http_1_1_only;
    config.max_request_body_size = 8;
    fixture service(config);
    service.server_.post("/ignore", [](const request &) { return response{http_code::no_content}; });
    service.server_.get("/ok", [](const request &) { return response{http_code::no_content}; });
    service.server_.post("/continue", [](const request &incoming) {
        return response{incoming.body() == "abc" ? http_code::no_content : http_code::bad_request};
    });
    service.start();

    const auto port = service.server_.local_address().port;
    http1::connection peer;
    peer.set_deadline(after(std::chrono::seconds{3}));
    REQUIRE_FALSE(peer.connect("127.0.0.1", port));
    std::error_code error;
    const auto write = [&](string_view bytes) {
        REQUIRE(rainy::foundation::io::write(peer, rainy::foundation::io::const_buffer{bytes.data(), bytes.size()}, error)
                == bytes.size());
        REQUIRE_FALSE(error);
    };
    const auto expect_reply = [&] {
        const auto head = peer.input.head(peer, error, 65536);
        REQUIRE_FALSE(error);
        CHECK(string_view{head}.starts_with("HTTP/1.1 204"));
    };

    write("POST /continue HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\nExpect: 100-continue\r\n\r\n");
    const auto interim = peer.input.head(peer, error, 65536);
    REQUIRE_FALSE(error);
    CHECK(string_view{interim}.starts_with("HTTP/1.1 100"));
    write("3\r\nabc\r\n0\r\n\r\n");
    expect_reply();

    write("POST /ignore HTTP/1.1\r\nHost: localhost\r\nContent-Length: 3\r\n\r\nabc");
    expect_reply();
    write("GET /ok HTTP/1.1\r\nHost: localhost\r\n\r\n");
    expect_reply();

    write("POST /ignore HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\n\r\n9\r\n");
    expect_reply();
    char remaining{};
    CHECK(peer.read_some({&remaining, 1}, error) == 0);
    CHECK(error != std::errc::timed_out);

    client agent(service.url);
    const auto later = agent.get("/ok");
    REQUIRE(later);
    CHECK(later->status() == http_code::no_content);
}

TEST_CASE("HTTP buffered growth bounds speculative storage and prefix copies", "[body-stream][buffer-growth]") {
    constexpr std::size_t block = implements::body_block_size;
    const string chunk(block, 'q');
    for (const std::size_t mib: {1u, 8u, 64u}) {
        const std::size_t size = mib * 1024u * 1024u;
        for (const bool hint: {false, true}) {
            string body;
            if (hint) {
                implements::reserve_body_hint(body, size, size);
                CHECK(body.capacity() <= 1024u * 1024u);
            }
            std::size_t copies = 0;
            std::size_t allocations = 0;
            while (body.size() < size) {
                const auto before = body.capacity();
                const auto prefix = body.size();
                REQUIRE_FALSE(implements::append_body(body, chunk, size));
                if (before != body.capacity()) {
                    ++allocations;
                    copies += prefix;
                }
            }
            CAPTURE(mib, hint, allocations, copies);
            CHECK(allocations <= 13);
            CHECK(copies < size);
            CHECK(body.capacity() == size);
            CHECK(body.size() == size);
            CHECK(body.front() == 'q');
            CHECK(body.back() == 'q');
            CHECK(implements::append_body(body, "x", size) == std::errc::message_size);
            CHECK(body.size() == size);
        }
    }
    string bounded;
    implements::reserve_body_hint(bounded, string::max_size(), 256);
    CHECK(bounded.capacity() <= 256);
    REQUIRE_FALSE(implements::append_body(bounded, "hello", 5));
    CHECK(implements::append_body(bounded, "!", 5) == std::errc::message_size);
    CHECK(bounded == "hello");
}

TEST_CASE("HTTP buffered responses preserve bytes and limits with and without a known size", "[body-stream][buffer-growth]") {
    constexpr std::size_t size = 1024u * 1024u + 7u;
    const string payload(size, 'b');
    for (const bool h2: {false, true}) {
        server_options config;
        config.protocol = protocol_for(h2);
        fixture service(config);
        service.server_.get("/known", [&](const request &) { return response{}.body(payload); });
        service.server_.get("/stream", [&](const request &) { return response{}.source(repeated(payload.size(), 'b')); });
        service.start();

        client_options options;
        options.protocol = config.protocol;
        options.max_response_body_size = size;
        client agent(service.url, options);
        for (const auto *path: {"/known", "/stream"}) {
            CAPTURE(h2, path);
            const auto reply = agent.get(path);
            REQUIRE(reply);
            CHECK(reply->body() == payload);
            options.max_response_body_size = size - 1;
            client limited(service.url, options);
            const auto over = limited.get(path);
            REQUIRE_FALSE(over);
            CHECK(over.error() == std::errc::message_size);
        }
    }
}
