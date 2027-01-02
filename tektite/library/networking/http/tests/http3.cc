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
#include <rainy/foundation/io/network/internet.hpp>
#include <rainy/foundation/io/network/socket.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/backend.hpp>
#include <rainy/networking/http/server.hpp>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
}

TEST_CASE("HTTP/3 versions are part of the HTTP model", "[http3]") {
    request message;
    message.version(http_version::http_3);
    CHECK(message.version() == http_version::http_3);
    CHECK(response{http_code::ok, http_version::http_3}.version() == http_version::http_3);
}

#if !RAINY_HAS_HTTP3
TEST_CASE("An unavailable HTTP/3 backend reports the same error from all HTTP entry points", "[http3]") {
    const auto unavailable = implements::make_error_code(implements::feature_error::http3_unavailable);
    CHECK(string_view{unavailable.category().name()} == "rainy.networking.http.feature");
    CHECK(unavailable.message() == "HTTP/3 is not available in this build");
    client_options config;
    config.protocol = protocol_policy::http_3_only;
    client agent("https://localhost", config);
    request message("GET", request_target{}.path("/"));
    CHECK(agent.send(message).error() == unavailable);
    CHECK(agent.send(message, [](string_view) -> std::error_code { return {}; }).error() == unavailable);
    CHECK(agent.get("/").error() == unavailable);
    CHECK(agent.post("/", "data").error() == unavailable);
    server_options server_config;
    server_config.protocol = protocol_policy::http_3_only;
    server service(server_config);
    CHECK(service.serve() == unavailable);
    CHECK(service.bind({"127.0.0.1", 0}) == unavailable);
    const auto local = service.local_address();
    CHECK(local.host.empty());
    CHECK(local.port == 0);
}
#else
namespace {
    string fixture(string_view filename) {
        const string_view source{__FILE__};
        auto result = string{source.substr(0, source.find_last_of("/\\") + 1)} + "fixtures/";
        result.append(filename.data(), filename.size());
        return result;
    }

    server_options server_config() {
        server_options options;
        options.protocol = protocol_policy::http_3_only;
        options.request_timeout = std::chrono::seconds{5};
        options.shutdown_timeout = std::chrono::milliseconds{500};
        options.tls = server_tls_options{fixture("localhost-cert.pem"), fixture("localhost-test-key.pem")};
        return options;
    }

    client_options client_config() {
        client_options options;
        options.protocol = protocol_policy::http_3_only;
        options.timeout = std::chrono::seconds{5};
        options.tls.ca_file = fixture("localhost-cert.pem");
        options.tls.server_name = "localhost";
        return options;
    }

    class running_server {
    public:
        running_server() : service(server_config()) {
        }
        ~running_server() {
            service.stop();
            if (thread.joinable()) {
                thread.join();
            }
        }

        void start() {
            REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
            port = service.local_address().port;
            REQUIRE(port != 0);
            thread.start([this] { error = service.serve(); });
        }

        string url() const {
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            string result{"https://127.0.0.1:"};
            result.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return result;
        }

        void stop() {
            service.stop();
            thread.join();
            CHECK_FALSE(error);
        }

        server service;
        rainy::foundation::concurrency::thread thread;
        std::error_code error;
        std::uint16_t port{};
    };

    body_source generate(std::size_t remaining, char byte) {
        return [remaining, byte](string &output, std::size_t limit) mutable -> std::error_code {
            const auto chunk = limit < 4096 ? limit : 4096;
            const auto count = remaining < chunk ? remaining : chunk;
            output.resize(count, byte);
            remaining -= count;
            return {};
        };
    }
}

TEST_CASE("HTTP/3 requires TLS and rejects proxy configuration", "[http3]") {
    auto options = client_config();
    CHECK(client("http://localhost", options).get("/").error() == std::errc::protocol_not_supported);
    options.proxy.emplace().host = "127.0.0.1";
    CHECK(client("https://localhost", options).get("/").error() == std::errc::protocol_not_supported);

    auto config = server_config();
    config.tls.reset();
    server service(config);
    CHECK(service.bind({"127.0.0.1", 0}) == std::errc::invalid_argument);
}

TEST_CASE("HTTP/3 sends buffered and streaming bodies through the same client and server", "[http3]") {
    constexpr std::size_t byte_count = 8 * 1024 * 1024;
    running_server server;
    server.service.get("/", [](const request &message) {
        return response{message.version() == http_version::http_3 ? http_code::ok : http_code::bad_request}.body("quic");
    });
    server.service.post("/echo", [](const request &message) { return response{}.body(message.body()); });
    server.service.get("/failure", [](const request &) -> response { throw 1; });
    server.service.post("/stream", [byte_count](const request &message) {
        std::size_t count = 0;
        bool correct = true;
        const auto read = message.read_body([&](string_view chunk) -> std::error_code {
            for (const char value: chunk) {
                correct = correct && value == 'u';
            }
            count += chunk.size();
            return {};
        });
        return read && correct && count == byte_count ? response{}.source(generate(count, 'd')) : response::error();
    });
    server.start();

    client agent(server.url(), client_config());
    const auto reply = agent.get("/");
    CAPTURE(reply.error().message());
    REQUIRE(reply);
    CHECK(reply->version() == http_version::http_3);
    CHECK(reply->body() == "quic");
    const auto echo = agent.post("/echo", "rainy");
    REQUIRE(echo);
    CHECK(echo->body() == "rainy");

    auto upload = request("POST", request_target{}.path("/stream"));
    upload.source(generate(byte_count, 'u'));
    std::size_t downloaded = 0;
    bool correct = true;
    const auto streamed = agent.send(upload, [&](string_view chunk) -> std::error_code {
        for (const char value: chunk) {
            correct = correct && value == 'd';
        }
        downloaded += chunk.size();
        return {};
    });
    CAPTURE(streamed.error().message());
    REQUIRE(streamed);
    CHECK(streamed->status() == http_code::ok);
    CHECK(streamed->body().empty());
    CHECK(downloaded == byte_count);
    CHECK(correct);

    const auto failed = agent.get("/failure");
    REQUIRE(failed);
    CHECK(failed->status() == http_code::internal_server_error);
    const auto cancelled = agent.send(request("GET", request_target{}.path("/")),
                                      [](string_view) { return std::make_error_code(std::errc::permission_denied); });
    CHECK(cancelled.error() == std::errc::permission_denied);
    agent.close_idle_connections();
    const auto reconnected = agent.get("/");
    CAPTURE(reconnected.error().value(), reconnected.error().message());
    REQUIRE(reconnected);
    server.stop();
}

TEST_CASE("Concurrent HTTP/3 calls share the origin connection", "[http3]") {
    using rainy::foundation::concurrency::thread;
    using rainy::foundation::concurrency::this_thread::get_id;
    rainy::foundation::concurrency::mutex mutex;
    thread::id worker;
    std::size_t calls{};
    bool reused = true;
    running_server server;
    server.service.get("/", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        if (calls++ == 0) {
            worker = get_id();
        } else {
            reused = reused && worker == get_id();
        }
        return response{}.body("ok");
    });
    server.start();
    client agent(server.url(), client_config());
    auto first = result{std::make_error_code(std::errc::not_connected)};
    auto second = first;
    thread a([&] { first = agent.get("/"); });
    thread b([&] { second = agent.get("/"); });
    a.join();
    b.join();
    REQUIRE(first);
    REQUIRE(second);
    CHECK(first->body() == "ok");
    CHECK(second->body() == "ok");
    server.stop();
    CHECK(calls == 2);
    CHECK(reused);
}

TEST_CASE("HTTP/3 request deadlines reset the stream and automatic stays on TCP", "[http3]") {
    rainy::foundation::concurrency::mutex mutex;
    rainy::foundation::concurrency::condition_variable changed;
    bool release = false;
    running_server server;
    server.service.get("/wait", [&](const request &) {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        changed.wait_for(lock, std::chrono::seconds{3}, [&] { return release; });
        return response{}.body("late");
    });
    server.service.get("/", [](const request &) { return response{}.body("ok"); });
    server.start();
    auto options = client_config();
    options.timeout = std::chrono::milliseconds{500};
    client agent(server.url(), options);
    REQUIRE(agent.get("/"));
    const auto timed_out = agent.get("/wait");
    {
        rainy::foundation::concurrency::unique_lock lock(mutex);
        release = true;
        changed.notify_one();
    }
    CHECK(timed_out.error() == std::errc::timed_out);
    CHECK(agent.get("/"));
    options.protocol = protocol_policy::automatic;
    CHECK_FALSE(client(server.url(), options).get("/"));
    server.stop();
}

TEST_CASE("HTTP/3 streaming deadline does not replay a request or extend the timeout", "[http3]") {
    std::size_t calls = 0;
    running_server server;
    server.service.get("/", [](const request &) { return response{}.body("ok"); });
    server.service.post("/stream", [&](const request &message) {
        ++calls;
        const auto read = message.read_body([](string_view) -> std::error_code { return {}; });
        return read ? response{}.source(generate(128 * 1024, 'd')) : response::error();
    });
    server.start();

    auto options = client_config();
    options.timeout = std::chrono::seconds{2};
    client agent(server.url(), options);
    REQUIRE(agent.get("/"));

    request upload("POST", request_target{}.path("/stream"));
    upload.source(generate(128 * 1024, 'u'));
    std::size_t received = 0;
    const auto timed_out = agent.send(upload, [&](string_view chunk) -> std::error_code {
        if (received == 0) {
            rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{2100});
        }
        received += chunk.size();
        return {};
    });

    CHECK(received > 0);
    CHECK(timed_out.error() == std::errc::timed_out);
    CHECK(agent.get("/"));
    server.stop();
    CHECK(calls == 1);
}

TEST_CASE("An unanswered HTTP/3 handshake respects the client deadline", "[http3]") {
    using rainy::foundation::io::net::ip::address_v4;
    using rainy::foundation::io::net::ip::udp;
    rainy::foundation::io::io_context context;
    udp::socket peer(context, udp::v4());
    std::error_code error;
    peer.bind({address_v4::loopback(), 0}, error);
    REQUIRE_FALSE(error);
    const auto port = peer.local_endpoint(error).port();
    REQUIRE_FALSE(error);
    REQUIRE(port != 0);
    char digits[5];
    const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
    string url{"https://127.0.0.1:"};
    url.append(digits, static_cast<std::size_t>(converted.ptr - digits));
    auto options = client_config();
    options.timeout = std::chrono::milliseconds{300};
    CHECK(client(url, options).get("/").error() == std::errc::timed_out);
}
#endif
