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
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/cors.hpp>
#include <rainy/networking/http/server.hpp>
#if RAINY_HAS_CXX20
#include <rainy/foundation/coroutine/coroutine.hpp>
#endif

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;

    rain_fn text_view(const string &text) noexcept -> string_view {
        return {text.data(), text.size()};
    }

    rain_fn concat(const string_view prefix, const string_view suffix) -> string {
        string result(prefix);
        result += suffix;
        return result;
    }

    rain_fn header_value(const response &reply, const string_view name) -> string_view {
        const auto lowered = string(name).to_lower_copy();
        for (const auto &field: reply.headers()) {
            if (field.name.to_lower_copy() == lowered) {
                return text_view(field.value);
            }
        }
        return {};
    }

    struct running_http {
        explicit running_http(server_options options = {}) : service(rainy::utility::move(options)) {
        }

        ~running_http() {
            service.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        rain_fn start() -> string {
            REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
            const auto port = service.local_address().port;
            REQUIRE(port != 0);
            worker.start([this] { serve_error = service.serve(); });
            char digits[6];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            return "http://127.0.0.1:" + string(digits, static_cast<std::size_t>(converted.ptr - digits));
        }

        server service;
        std::error_code serve_error;
        rainy::foundation::concurrency::thread worker;
    };

    rain_fn make_client_options(const protocol_policy protocol) -> client_options {
        client_options options;
        options.protocol = protocol;
        options.timeout = std::chrono::seconds{8};
        return options;
    }

    TEST_CASE("HTTP optional route segments keep exact, required, optional and wildcard precedence", "[network-ext][routing]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.get("/items/fixed", [](const request &) { return response::ok("exact"); });
            app.service.get("/items/{id?}", [](const request &req) {
                auto body = concat("optional:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            app.service.get("/items/{id}", [](const request &req) {
                auto body = concat("required:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            app.service.get("/items/*", [](const request &req) {
                auto body = concat("wildcard:", req.path_param("*"));
                return response::ok(text_view(body));
            });
            app.service.get("/only/{id?}", [](const request &req) {
                auto body = concat("only:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.get("/items/fixed");
            REQUIRE(reply);
            CHECK(reply->body() == "exact");

            reply = agent.get("/items/42");
            REQUIRE(reply);
            CHECK(reply->body() == "required:42");

            reply = agent.get("/items");
            REQUIRE(reply);
            CHECK(reply->body() == "optional:");

            reply = agent.get("/items/");
            REQUIRE(reply);
            CHECK(reply->body() == "wildcard:");

            reply = agent.get("/items/a/b");
            REQUIRE(reply);
            CHECK(reply->body() == "wildcard:a/b");

            reply = agent.get("/only");
            REQUIRE(reply);
            CHECK(reply->body() == "only:");

            reply = agent.get("/only/7");
            REQUIRE(reply);
            CHECK(reply->body() == "only:7");

            reply = agent.get("/only/");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::not_found);

            reply = agent.get("/only/7/");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::not_found);
        }
    }

    TEST_CASE("Only the last segment can disappear after a required route parameter", "[network-ext][routing]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            server_options config;
            config.protocol = protocol;
            running_http app(config);
            app.service.get("/teams/{id}/{tab?}", [](const request &req) {
                auto body = concat(req.path_param("id"), ":");
                body += req.path_param("tab");
                return response::ok(text_view(body));
            });
            client agent(text_view(app.start()), make_client_options(protocol));
            const auto missing = agent.get("/teams");
            REQUIRE(missing);
            CHECK(missing->status() == http_code::not_found);
            const auto summary = agent.get("/teams/42");
            REQUIRE(summary);
            CHECK(summary->body() == "42:");
            const auto detail_reply = agent.get("/teams/42/members");
            REQUIRE(detail_reply);
            CHECK(detail_reply->body() == "42:members");
        }
    }

    TEST_CASE("HTTP optional route segments preserve method handling, Allow and HEAD", "[network-ext][routing]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.post("/shadow/{id}", [](const request &req) {
                auto body = concat("required-post:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            app.service.get("/shadow/{id?}", [](const request &req) {
                auto body = concat("optional-get:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            app.service.get("/shadow/fixed", [](const request &) { return response::ok("exact-get"); });
            app.service.get("/allowed/{id?}", [](const request &req) {
                auto body = concat("allowed-get:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            app.service.post("/allowed/{id?}", [](const request &req) { return response::ok(req.body()); });
            app.service.get("/explicit/{id?}", [](const request &) { return response::ok("get").header("X-Handler", "get"); });
            app.service.head("/explicit/{id?}", [](const request &) { return response::ok("head").header("X-Handler", "head"); });
            app.service.get("/order/{first?}", [](const request &) { return response::ok("first"); });
            app.service.get("/order/{second?}", [](const request &) { return response::ok("second"); });
            app.service.get("/same/{first}", [](const request &) { return response::ok("first"); });
            app.service.get("/same/{second}", [](const request &) { return response::ok("second"); });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.get("/shadow/fixed");
            REQUIRE(reply);
            CHECK(reply->body() == "exact-get");

            reply = agent.post("/shadow/fixed", "ignored");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::method_not_allowed);
            CHECK(header_value(*reply, "Allow") == "GET, HEAD");

            reply = agent.post("/shadow/1", "ignored");
            REQUIRE(reply);
            CHECK(reply->body() == "required-post:1");

            reply = agent.put("/shadow/1", "ignored");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::method_not_allowed);
            CHECK(header_value(*reply, "Allow") == "POST");

            reply = agent.post("/shadow", "ignored");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::method_not_allowed);
            CHECK(header_value(*reply, "Allow") == "GET, HEAD");

            reply = agent.head("/allowed/5");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body().empty());
            CHECK(header_value(*reply, "Content-Length") == "13");

            reply = agent.head("/allowed");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body().empty());
            CHECK(header_value(*reply, "Content-Length") == "12");

            reply = agent.put("/allowed/5", "ignored");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::method_not_allowed);
            CHECK(header_value(*reply, "Allow") == "GET, HEAD, POST");

            reply = agent.head("/explicit/5");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body().empty());
            CHECK(header_value(*reply, "X-Handler") == "head");

            reply = agent.get("/explicit/5");
            REQUIRE(reply);
            CHECK(reply->body() == "get");
            CHECK(header_value(*reply, "X-Handler") == "get");

            reply = agent.get("/order/x");
            REQUIRE(reply);
            CHECK(reply->body() == "first");

            reply = agent.get("/same/x");
            REQUIRE(reply);
            CHECK(reply->body() == "first");
        }
    }

    TEST_CASE("HTTP grouped optional routes keep middleware ordering, short-circuit and snapshots", "[network-ext][routing]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.use([](const request &req, const server::next_handler &next) {
                if (req.header("X-Outer-Block") == "1") {
                    return response{http_code::unauthorized}.header("X-Outer", "blocked");
                }
                auto reply = next();
                reply.header("X-Outer", "wrapped");
                return reply;
            });
            app.service.group("/api/", [&](server &routes) {
                routes.use([](const request &req, const server::next_handler &next) {
                    if (req.header("X-Inner-Block") == "1") {
                        return response{http_code::forbidden}.header("X-Inner", "blocked");
                    }
                    auto reply = next();
                    reply.header("X-Inner", "wrapped");
                    return reply;
                });
                routes.get("/things/{id?}", [](const request &req) {
                    auto body = concat("thing:", req.path_param("id"));
                    return response::ok(text_view(body)).header("X-Handler", "yes");
                });
                routes.get("/exact", [](const request &) { return response::ok("exact"); });
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.get("/api/things");
            REQUIRE(reply);
            CHECK(reply->body() == "thing:");
            CHECK(header_value(*reply, "X-Outer") == "wrapped");
            CHECK(header_value(*reply, "X-Inner") == "wrapped");
            CHECK(header_value(*reply, "X-Handler") == "yes");

            reply = agent.get("/api/things/7");
            REQUIRE(reply);
            CHECK(reply->body() == "thing:7");
            CHECK(header_value(*reply, "X-Outer") == "wrapped");
            CHECK(header_value(*reply, "X-Inner") == "wrapped");
            CHECK(header_value(*reply, "X-Handler") == "yes");

            reply = agent.get("/api/exact");
            REQUIRE(reply);
            CHECK(reply->body() == "exact");

            reply = agent.get("/api/things/7", {{"X-Inner-Block", "1"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::forbidden);
            CHECK(header_value(*reply, "X-Inner") == "blocked");
            CHECK(header_value(*reply, "X-Outer") == "wrapped");
            CHECK(header_value(*reply, "X-Handler").empty());

            reply = agent.get("/api/things/7", {{"X-Outer-Block", "1"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::unauthorized);
            CHECK(header_value(*reply, "X-Outer") == "blocked");
            CHECK(header_value(*reply, "X-Inner").empty());
            CHECK(header_value(*reply, "X-Handler").empty());

            reply = agent.get("/api/things/");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::not_found);

            app.service.get("/api/late", [](const request &) { return response::ok("late"); });
            app.service.use([](const request &, const server::next_handler &next) {
                auto reply = next();
                reply.header("X-Late", "must-not-appear");
                return reply;
            });

            reply = agent.get("/api/late");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::not_found);
            CHECK(header_value(*reply, "X-Late").empty());

            reply = agent.get("/api/things/8");
            REQUIRE(reply);
            CHECK(reply->body() == "thing:8");
            CHECK(header_value(*reply, "X-Late").empty());
        }
    }

#if RAINY_HAS_CXX20
    TEST_CASE("HTTP optional route segments work with coroutine handlers", "[network-ext][routing][coroutine]") {
        using rainy::foundation::coroutine::task;
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.get("/async/{id?}", [](const request &req) -> task<response> {
                auto body = concat("async:", req.path_param("id"));
                co_return response::ok(text_view(body));
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.get("/async");
            REQUIRE(reply);
            CHECK(reply->body() == "async:");

            reply = agent.get("/async/9");
            REQUIRE(reply);
            CHECK(reply->body() == "async:9");
        }
    }

    TEST_CASE("HTTP async optional route preserves middleware short-circuit", "[network-ext][routing][coroutine]") {
        using rainy::foundation::coroutine::task;
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            auto calls = rainy::core::memory::make_shared<rainy::core::concurrency::atomic<int>>(0);
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.use([](const request &req, const server::next_handler &next) {
                if (req.header("X-Block") == "1") {
                    return response{http_code::forbidden};
                }
                return next();
            });
            app.service.get("/async/{id?}", [calls](const request &req) -> task<response> {
                calls->fetch_add(1);
                auto body = concat("async:", req.path_param("id"));
                co_return response::ok(text_view(body));
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto blocked = agent.get("/async/9", {{"X-Block", "1"}});
            REQUIRE(blocked);
            CHECK(blocked->status() == http_code::forbidden);

            auto reply = agent.get("/async/9");
            REQUIRE(reply);
            CHECK(reply->body() == "async:9");
            CHECK(calls->load() == 1);
        }
    }
#endif

    TEST_CASE("HTTP CORS helper validates credentials and explicit origin whitelist", "[network-ext][cors]") {
        cors_options wildcard_origin;
        wildcard_origin.allowed_origins = {"*"};
        wildcard_origin.allow_credentials = true;
        CHECK_THROWS_AS(cors(wildcard_origin), rainy::core::exceptions::logic::logic_error);

        cors_options wildcard_method;
        wildcard_method.allowed_origins = {"https://app.example"};
        wildcard_method.allowed_methods = {"*"};
        wildcard_method.allow_credentials = true;
        CHECK_THROWS_AS(cors(wildcard_method), rainy::core::exceptions::logic::logic_error);

        cors_options wildcard_header;
        wildcard_header.allowed_origins = {"https://app.example"};
        wildcard_header.allowed_headers = {"*"};
        wildcard_header.allow_credentials = true;
        CHECK_THROWS_AS(cors(wildcard_header), rainy::core::exceptions::logic::logic_error);

        wildcard_header.allowed_headers = {"X-Test, *"};
        CHECK_THROWS_AS(cors(wildcard_header), rainy::core::exceptions::logic::logic_error);

        cors_options wildcard_exposed;
        wildcard_exposed.allowed_origins = {"https://app.example"};
        wildcard_exposed.exposed_headers = {"*"};
        wildcard_exposed.allow_credentials = true;
        CHECK_THROWS_AS(cors(wildcard_exposed), rainy::core::exceptions::logic::logic_error);

        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            cors_options options;
            options.allowed_origins = {"https://app.example"};
            options.allow_credentials = true;
            options.allowed_methods = {"GET", "POST"};
            options.allowed_headers = {"Content-Type", "X-Test"};
            options.exposed_headers = {"X-Out"};
            options.max_age = std::chrono::seconds{600};
            options.handle_preflight = false;

            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.use(cors(options));
            app.service.get("/cors/{id?}", [](const request &req) {
                auto body = concat("cors:", req.path_param("id"));
                return response::ok(text_view(body));
            });
            app.service.post("/cors/{id?}", [](const request &req) { return response::ok(req.body()); });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.get("/cors/9", {{"Origin", "https://app.example"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body() == "cors:9");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "https://app.example");
            CHECK(header_value(*reply, "Access-Control-Allow-Credentials") == "true");
            CHECK(header_value(*reply, "Access-Control-Expose-Headers") == "X-Out");
            CHECK(header_value(*reply, "Vary") == "Origin");

            reply = agent.post("/cors", "posted", "text/plain", {{"Origin", "https://app.example"}});
            REQUIRE(reply);
            CHECK(reply->body() == "posted");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "https://app.example");

            reply = agent.get("/cors/9", {{"Origin", "https://evil.example"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body() == "cors:9");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin").empty());
            CHECK(header_value(*reply, "Access-Control-Allow-Credentials").empty());
            CHECK(header_value(*reply, "Access-Control-Expose-Headers").empty());
            CHECK(header_value(*reply, "Vary") == "Origin");

            reply = agent.get("/cors/9");
            REQUIRE(reply);
            CHECK(reply->body() == "cors:9");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin").empty());
            CHECK(header_value(*reply, "Vary").empty());

            reply = agent.options("/cors", {{"Origin", "https://app.example"}, {"Access-Control-Request-Method", "POST"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::method_not_allowed);
            CHECK(header_value(*reply, "Allow") == "GET, HEAD, POST");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "https://app.example");
        }

        cors_options wildcard;
        wildcard.allowed_origins = {"*"};
        wildcard.allowed_methods = {"GET"};
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.use(cors(wildcard));
            app.service.get("/wild", [](const request &) { return response::ok("wild"); });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.get("/wild", {{"Origin", "https://any.example"}});
            REQUIRE(reply);
            CHECK(reply->body() == "wild");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "*");
            CHECK(header_value(*reply, "Access-Control-Allow-Credentials").empty());
            CHECK(header_value(*reply, "Vary").empty());
        }
    }

    TEST_CASE("HTTP CORS helper handles preflight only when explicitly enabled", "[network-ext][cors]") {
        cors_options options;
        options.allowed_origins = {"https://app.example"};
        options.allow_credentials = true;
        options.allowed_methods = {"GET", "POST"};
        options.allowed_headers = {"Content-Type", "X-Test"};
        options.exposed_headers = {"X-Out"};
        options.max_age = std::chrono::seconds{600};
        options.handle_preflight = true;

        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            auto calls = rainy::core::memory::make_shared<rainy::core::concurrency::atomic<int>>(0);
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.use(cors(options));
            app.service.post("/preflight", [calls](const request &req) {
                calls->fetch_add(1);
                return response::ok(req.body());
            });
            app.service.get("/preflight", [calls](const request &) {
                calls->fetch_add(1);
                return response::ok("got");
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.options("/preflight", {{"Origin", "https://app.example"},
                                                      {"Access-Control-Request-Method", "POST"},
                                                      {"Access-Control-Request-Headers", "content-type, x-test"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::no_content);
            CHECK(reply->body().empty());
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "https://app.example");
            CHECK(header_value(*reply, "Access-Control-Allow-Credentials") == "true");
            CHECK(header_value(*reply, "Access-Control-Allow-Methods") == "GET, POST");
            CHECK(header_value(*reply, "Access-Control-Allow-Headers") == "Content-Type, X-Test");
            CHECK(header_value(*reply, "Access-Control-Max-Age") == "600");
            CHECK(header_value(*reply, "Vary") == "Origin");
            CHECK(calls->load() == 0);

            reply = agent.options("/preflight", {{"Origin", "https://app.example"}, {"Access-Control-Request-Method", "post"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::forbidden);

            reply = agent.options("/preflight", {{"Origin", "https://app.example"},
                                                 {"Access-Control-Request-Method", "POST"},
                                                 {"Access-Control-Request-Headers", "X-Test"},
                                                 {"Access-Control-Request-Headers", "X-Other"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::forbidden);
            CHECK(calls->load() == 0);

            reply = agent.options(
                "/preflight",
                {{"Origin", "https://app.example"}, {"Origin", "https://other.example"}, {"Access-Control-Request-Method", "POST"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::bad_request);
            CHECK(header_value(*reply, "Access-Control-Allow-Origin").empty());

            reply = agent.options("/preflight", {{"Origin", "https://evil.example"}, {"Access-Control-Request-Method", "POST"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::forbidden);
            CHECK(header_value(*reply, "Access-Control-Allow-Origin").empty());
            CHECK(calls->load() == 0);

            reply = agent.options("/preflight", {{"Origin", "https://app.example"}, {"Access-Control-Request-Method", "DELETE"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::forbidden);
            CHECK(calls->load() == 0);

            reply = agent.options("/preflight", {{"Origin", "https://app.example"},
                                                 {"Access-Control-Request-Method", "POST"},
                                                 {"Access-Control-Request-Headers", "x-test, x-forbidden"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::forbidden);
            CHECK(calls->load() == 0);

            reply = agent.options("/preflight", {{"Origin", "https://app.example"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::method_not_allowed);
            CHECK(header_value(*reply, "Allow") == "POST, GET, HEAD");
            CHECK(calls->load() == 0);

            reply = agent.post("/preflight", "posted", "text/plain", {{"Origin", "https://app.example"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body() == "posted");
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "https://app.example");
            CHECK(header_value(*reply, "Access-Control-Allow-Credentials") == "true");
            CHECK(header_value(*reply, "Access-Control-Expose-Headers") == "X-Out");
            CHECK(calls->load() == 1);
        }

        cors_options wildcard;
        wildcard.allowed_origins = {"*"};
        wildcard.allowed_methods = {"GET"};
        wildcard.handle_preflight = true;
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.use(cors(wildcard));
            app.service.get("/wild", [](const request &) { return response::ok("wild"); });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.options("/wild", {{"Origin", "https://any.example"}, {"Access-Control-Request-Method", "GET"}});
            REQUIRE(reply);
            CHECK(reply->status() == http_code::no_content);
            CHECK(header_value(*reply, "Access-Control-Allow-Origin") == "*");
            CHECK(header_value(*reply, "Access-Control-Allow-Credentials").empty());
            CHECK(header_value(*reply, "Access-Control-Allow-Methods") == "GET");
            CHECK(header_value(*reply, "Vary").empty());
        }
    }
}
