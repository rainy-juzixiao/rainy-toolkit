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
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/willow/json.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/json.hpp>
#include <rainy/networking/http/server.hpp>
#include <system_error>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using rainy::foundation::willow::document;
    using rainy::foundation::willow::json::facade;

    rain_fn text_view(const string &text) noexcept -> string_view {
        return {text.data(), text.size()};
    }

    rain_fn concat(const string_view prefix, const string_view suffix) -> string {
        string result(prefix);
        result += suffix;
        return result;
    }

    rain_fn make_request(const string_view body, const string_view content_type) -> request {
        request_target target;
        target.path("/json");
        request value("POST", rainy::utility::move(target));
        if (!content_type.empty()) {
            header_fields fields;
            fields.push_back({"Content-Type", string(content_type)});
            value.headers(rainy::utility::move(fields));
        }
        if (!body.empty()) {
            value.body(body);
        }
        return value;
    }

    rain_fn make_utf8_request(const string_view bytes) -> request {
        string body("{\"s\":\"");
        body.append(bytes.data(), bytes.size());
        body += "\"}";
        return make_request(text_view(body), "application/json");
    }

    rain_fn make_client_options(const protocol_policy protocol) -> client_options {
        client_options options;
        options.protocol = protocol;
        options.timeout = std::chrono::seconds{8};
        return options;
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

    TEST_CASE("JSON response helper serializes Willow documents and handles scalars", "[network-ext][json]") {
        auto parsed =
            rainy::foundation::willow::json::parse(R"({"中文":"你好","items":[1,2,3],"flag":true,"nothing":null,"face":"😀"})");
        response reply = json_response(parsed);
        CHECK(reply.status() == http_code::ok);
        CHECK(reply.content_type() == "application/json");
        auto reparsed = rainy::foundation::willow::json::parse(reply.body());
        CHECK(reparsed["中文"].as_string() == "你好");
        CHECK(reparsed["items"].is_array());
        CHECK(reparsed["items"].size() == 3);
        CHECK(reparsed["items"][0].as_integer() == 1);
        CHECK(reparsed["flag"].as_bool());
        CHECK(reparsed["nothing"].is_null());
        CHECK(reparsed["face"].as_string() == "😀");

        response created = json_response(parsed.as_document(), http_code::created);
        CHECK(created.status() == http_code::created);
        CHECK(created.content_type() == "application/json");
        CHECK(rainy::foundation::willow::json::parse(created.body())["中文"].as_string() == "你好");

        response scalar = json_response(facade<document>(42));
        CHECK(scalar.content_type() == "application/json");
        auto scalar_value = rainy::foundation::willow::json::parse(scalar.body());
        CHECK(scalar_value.is_integer());
        CHECK(scalar_value.as_integer() == 42);

        auto array = rainy::foundation::willow::json::parse("[1,\"二\",false,null]").as_document();
        response array_reply = json_response(array, http_code::accepted);
        CHECK(array_reply.status() == http_code::accepted);
        auto array_value = rainy::foundation::willow::json::parse(array_reply.body());
        CHECK(array_value.is_array());
        CHECK(array_value.size() == 4);
        CHECK(array_value[1].as_string() == "二");
    }

    TEST_CASE("JSON reader accepts objects, arrays, scalars and media type parameters", "[network-ext][json]") {
        {
            std::error_code error = std::make_error_code(std::errc::io_error);
            auto value = read_json(make_request(R"({"中文":"你好","数组":[1,2,3],"值":true,"脸":"😀"})", "application/json"), error);
            REQUIRE(value);
            CHECK_FALSE(error);
            CHECK((*value)["中文"].as_string() == "你好");
            CHECK((*value)["数组"].is_array());
            CHECK((*value)["数组"].size() == 3);
            CHECK((*value)["数组"][2].as_integer() == 3);
            CHECK((*value)["值"].as_bool());
            CHECK((*value)["脸"].as_string() == "😀");
        }
        {
            std::error_code error;
            auto value = read_json(make_request("[1, 2.5, \"三\", false, null]", "application/json"), error);
            REQUIRE(value);
            CHECK_FALSE(error);
            CHECK(value->is_array());
            CHECK(value->size() == 5);
            CHECK((*value)[0].as_integer() == 1);
            CHECK((*value)[1].as_float() == 2.5);
            CHECK((*value)[2].as_string() == "三");
            CHECK_FALSE((*value)[3].as_bool());
            CHECK((*value)[4].is_null());
        }
        {
            std::error_code error;
            auto value = read_json(make_request("\"中文\"", "application/json"), error);
            REQUIRE(value);
            CHECK(value->is_string());
            CHECK(value->as_string() == "中文");
        }
        {
            std::error_code error;
            auto value = read_json(make_request("42", "application/json"), error);
            REQUIRE(value);
            CHECK(value->is_integer());
            CHECK(value->as_integer() == 42);
        }
        {
            std::error_code error;
            auto value = read_json(make_request("true", "application/json"), error);
            REQUIRE(value);
            CHECK(value->is_bool());
            CHECK(value->as_bool());
        }
        {
            std::error_code error;
            auto value = read_json(make_request("null", "application/json"), error);
            REQUIRE(value);
            CHECK(value->is_null());
        }

        const char *media_types[] = {"Application/JSON; charset=UTF-8",
                                     "application/json; charset=\"utf-8\"",
                                     "application/json; profile=\"item;a=b\"; charset=UTF-8",
                                     "application/json; profile=\"a;b\"",
                                     "application/json; version=1",
                                     "application/problem+json",
                                     "application/vnd.api+JSON",
                                     " application/json ; charset=utf8 "};
        for (const auto *media_type: media_types) {
            CAPTURE(media_type);
            std::error_code error;
            auto value = read_json(make_request(R"({"ok":true})", media_type), error);
            REQUIRE(value);
            CHECK_FALSE(error);
            CHECK((*value)["ok"].as_bool());
        }
    }

    TEST_CASE("JSON reader rejects wrong media types, invalid JSON and invalid UTF-8", "[network-ext][json]") {
        const char *media_types[] = {"",
                                     "text/plain",
                                     "application/xml",
                                     "application/bad name+json",
                                     "application/json; version=\"open",
                                     "application/json; version=has spaces",
                                     "application/json; charset=utf8; Charset=utf-8",
                                     "json",
                                     "application/",
                                     "/json",
                                     "application/json; charset=iso-8859-1",
                                     "application/json; charset",
                                     "application/json;",
                                     "application/json; =utf-8",
                                     "application/json; charset="};
        for (const auto *media_type: media_types) {
            CAPTURE(media_type);
            std::error_code error;
            auto value = read_json(make_request(R"({"a":1})", media_type), error);
            CHECK_FALSE(value);
            CHECK(error == std::errc::invalid_argument);
        }

        const char *bodies[] = {"", "   ", "{", "[1,", "tru", "{\"a\":1} trailing", "\"unterminated", "{]", "01"};
        for (const auto *body: bodies) {
            CAPTURE(body);
            std::error_code error;
            auto value = read_json(make_request(body, "application/json"), error);
            CHECK_FALSE(value);
            CHECK(error == std::errc::invalid_argument);
        }

        const char *invalid_utf8[] = {"\xC3\x28", "\xC0\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xE4\xB8", "\x80"};
        for (const auto *bytes: invalid_utf8) {
            CAPTURE(bytes);
            string_view view(bytes);
            std::error_code error;
            auto value = read_json(make_utf8_request(view), error);
            CHECK_FALSE(value);
            CHECK(error == std::errc::invalid_argument);
        }
    }

    TEST_CASE("JSON helpers round-trip real H1 and H2 POST requests", "[network-ext][json]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            auto seen = rainy::core::memory::make_shared<rainy::core::concurrency::atomic<int>>(0);
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.post("/echo", [seen](const request &req) {
                if (req.header("Content-Type") != "application/json") {
                    return response{http_code::unsupported_media_type};
                }
                std::error_code error;
                auto value = read_json(req, error);
                if (!value) {
                    return response{http_code::bad_request};
                }
                seen->fetch_add(1);
                return json_response(*value);
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto object = rainy::foundation::willow::json::parse(R"({"中文":"你好","items":[1,2,3],"flag":true})");
            auto reply = post_json(agent, "/echo", object);
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->content_type() == "application/json");
            auto echoed = rainy::foundation::willow::json::parse(reply->body());
            CHECK(echoed["中文"].as_string() == "你好");
            CHECK(echoed["items"].size() == 3);
            CHECK(echoed["flag"].as_bool());

            auto array = rainy::foundation::willow::json::parse("[1,\"二\",false]").as_document();
            reply = post_json(agent, "/echo", array);
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            auto echoed_array = rainy::foundation::willow::json::parse(reply->body());
            CHECK(echoed_array.is_array());
            CHECK(echoed_array[1].as_string() == "二");

            reply = post_json(agent, "/echo", facade<document>(42));
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            auto echoed_scalar = rainy::foundation::willow::json::parse(reply->body());
            CHECK(echoed_scalar.is_integer());
            CHECK(echoed_scalar.as_integer() == 42);
            CHECK(seen->load() == 3);
        }
    }

    TEST_CASE("JSON reader preserves request size limits", "[network-ext][json]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            auto calls = rainy::core::memory::make_shared<rainy::core::concurrency::atomic<int>>(0);
            server_options configuration;
            configuration.protocol = protocol;
            configuration.max_request_body_size = 24;
            running_http app(configuration);
            app.service.post("/limited", [calls](const request &req) {
                std::error_code error;
                auto value = read_json(req, error);
                calls->fetch_add(1);
                if (!value) {
                    return response{http_code::bad_request};
                }
                return json_response(*value);
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.post("/limited", R"({"a":1})", "application/json");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(rainy::foundation::willow::json::parse(reply->body())["a"].as_integer() == 1);
            CHECK(calls->load() == 1);

            string large("{\"s\":\"");
            large += string(32, 'x');
            large += "\"}";
            reply = agent.post("/limited", text_view(large), "application/json");
            CAPTURE(reply.error());
            if (protocol == protocol_policy::http_1_1_only) {
                REQUIRE(reply);
                CHECK(reply->status() == http_code::payload_too_large);
            } else {
                CHECK_FALSE(reply);
                CHECK((reply.error() == std::errc::connection_reset || reply.error() == std::errc::connection_aborted));
            }
            CHECK(calls->load() == 1);
        }
    }

    TEST_CASE("JSON reader reads a streaming body once and reuses the cached request body", "[network-ext][json]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            server_options configuration;
            configuration.protocol = protocol;
            running_http app(configuration);
            app.service.post("/twice", [](const request &req) {
                std::error_code first_error;
                std::error_code second_error;
                auto first = read_json(req, first_error);
                auto second = read_json(req, second_error);
                if (!first || !second || first_error || second_error) {
                    return response{http_code::bad_request};
                }
                string body = rainy::foundation::willow::json::dump(*first);
                body += "|";
                body += rainy::foundation::willow::json::dump(*second);
                body += "|";
                body += req.body();
                return response::ok(text_view(body));
            });
            client agent(text_view(app.start()), make_client_options(protocol));

            auto reply = agent.post("/twice", R"({"a":1})", "application/json");
            REQUIRE(reply);
            CHECK(reply->status() == http_code::ok);
            CHECK(reply->body() == R"({"a":1}|{"a":1}|{"a":1})");
        }
    }

    TEST_CASE("JSON reader does not invent a document after a drained streaming body", "[network-ext][json]") {
        server_options configuration;
        configuration.protocol = protocol_policy::http_1_1_only;
        running_http app(configuration);
        app.service.use([](const request &req, const server::next_handler &next) {
            if (req.header("X-Drain") == "1") {
                body_sink sink = [](string_view) -> std::error_code { return {}; };
                (void) req.read_body(rainy::utility::move(sink));
            }
            return next();
        });
        app.service.post("/drained", [](const request &req) {
            std::error_code error;
            auto value = read_json(req, error);
            if (value) {
                return response::ok("parsed");
            }
            if (error != std::errc::invalid_argument) {
                return response{http_code::internal_server_error};
            }
            return response{http_code::bad_request};
        });
        client agent(text_view(app.start()), make_client_options(protocol_policy::http_1_1_only));

        auto reply = agent.post("/drained", R"({"a":1})", "application/json", {{"X-Drain", "1"}});
        REQUIRE(reply);
        CHECK(reply->status() == http_code::bad_request);

        reply = agent.post("/drained", R"({"a":1})", "application/json");
        REQUIRE(reply);
        CHECK(reply->status() == http_code::ok);
        CHECK(reply->body() == "parsed");
    }
}
