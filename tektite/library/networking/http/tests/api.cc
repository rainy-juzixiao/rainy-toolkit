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
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/server.hpp>

TEST_CASE("HTTP URL parsing") {
    using namespace rainy::networking::http;
    std::error_code error;
    const auto absolute = parse_url("HTTPS://[::1]:8443?key=value#section", error);
    REQUIRE_FALSE(error);
    CHECK(absolute.form() == request_target_form::absolute);
    CHECK(absolute.scheme() == "https");
    CHECK(absolute.host() == "::1");
    REQUIRE(absolute.port());
    CHECK(*absolute.port() == 8443);
    CHECK(absolute.path() == "/");
    CHECK(absolute.query() == "key=value");

    static_cast<void>(parse_url("https://user@example.test/a", error));
    CHECK(error == std::errc::invalid_argument);
    const auto relative = parse_url("/items?q=a", error);
    REQUIRE_FALSE(error);
    CHECK(relative.path() == "/items");
    CHECK(relative.query() == "q=a");
}

TEST_CASE("HTTP public models and result") {
    using namespace rainy::networking::http;
    request message;
    message.headers({{"X-Example", "value"}});
    CHECK(message.header("x-eXAMPLE") == "value");
    CHECK(message.header("missing").empty());
    CHECK(message.path_param("id").empty());

    response reply{http_code::not_found, http_version::http_2};
    reply.header("X-Example", "value");
    const result success{rainy::utility::move(reply)};
    REQUIRE(success.has_value());
    CHECK_FALSE(success.error());
    CHECK(success->status() == http_code::not_found);
    CHECK((*success).version() == http_version::http_2);
    REQUIRE(success->headers().size() == 1);
    CHECK(success->headers().front().value == "value");

    const result failure{std::make_error_code(std::errc::protocol_not_supported)};
    CHECK_FALSE(failure.has_value());
    CHECK(failure.operator->() == nullptr);
    CHECK_THROWS_AS(static_cast<void>(*failure), std::system_error);
}

TEST_CASE("HTTP/1.1 policy rejects an explicit HTTP/2 request") {
    using namespace rainy::networking::http;
    client_options options;
    options.protocol = protocol_policy::http_1_1_only;
    client agent(options);
    request_target target;
    target.scheme("https").host("example.test").path("/");
    const request message{"GET", rainy::utility::move(target), http_version::http_2};
    CHECK(agent.send(message).error() == std::errc::protocol_not_supported);
}
