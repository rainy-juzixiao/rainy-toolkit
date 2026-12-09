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
#include <rainy/networking/http/method.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/status.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("http status") {
    using namespace rainy::networking::http;
    STATIC_REQUIRE(http_code_to_msg(http_code::ok) == "OK");
    STATIC_REQUIRE(http_code_to_msg(http_code::not_modified) == "Not Modified");
    STATIC_REQUIRE(http_code_to_msg(http_code::unauthorized) == "Unauthorized");
    STATIC_REQUIRE(http_code_to_msg(http_code::insufficient_storage) == "Insufficient Storage");
    STATIC_REQUIRE(http_code_to_msg(http_code::not_extended) == "Not Extended");
    STATIC_REQUIRE(http_code_to_msg(static_cast<http_code>(599)) == "");
}

TEST_CASE("http method") {
    using namespace rainy::networking::http;
    REQUIRE(string_to_request_method("GET") == request_method::get);
    REQUIRE(string_to_request_method("NOT-A-METHOD") == request_method::unknown);
    STATIC_REQUIRE(request_method_to_string(request_method::unknown) == "");
    STATIC_REQUIRE(request_method_to_string(request_method::get) == "GET");
}

TEST_CASE("http request") {
    using namespace rainy::networking::http;
    request_target target;
    target.scheme("https");
    target.host("example.test");
    target.path("/items");
    target.query("sort=asc");
    target.port(443);
    request req{"POST", target};

    REQUIRE(req.method() == "POST");
    REQUIRE(req.target().scheme() == "https");
    REQUIRE(req.target().host() == "example.test");
    REQUIRE(req.target().path() == "/items");
    REQUIRE(req.target().port().has_value());
    REQUIRE(*req.target().port() == 443);
    REQUIRE(req.version() == http_version::http_1_1);

    req.headers({{"X-Trace", "first"}, {"X-Trace", "second"}});
    req.body("payload");
    REQUIRE(req.header("x-trace") == "first");
    REQUIRE(req.header("Expect").empty());

    request copy = req;
    REQUIRE(copy.headers().size() == 2);
    REQUIRE(copy.body() == "payload");
    request_target changed_target = target;
    changed_target.host("another.test");
    copy.target(changed_target);
    REQUIRE(req.target().host() == "example.test");

    req.swap(copy);
    REQUIRE(req.target().host() == "another.test");
    REQUIRE(copy.target().host() == "example.test");

    req.clear();
    REQUIRE(req.method().empty());
    REQUIRE(req.target().host().empty());
    REQUIRE_FALSE(req.target().port().has_value());
    REQUIRE(req.headers().empty());
    REQUIRE(req.body().empty());
}

TEST_CASE("http2 request target") {
    using namespace rainy::networking::http;
    request_target target;
    target.scheme("https");
    target.host("example.test");
    target.path("/search");
    target.query("q=rainy");
    request req{"GET", target, http_version::http_2};
    REQUIRE(req.version() == http_version::http_2);
    REQUIRE(req.target().host() == "example.test");
    REQUIRE(req.target().path() == "/search");
    REQUIRE(req.target().query() == "q=rainy");

    request_target tunnel;
    tunnel.host("example.test");
    tunnel.port(443);
    req = request{"CONNECT", tunnel, http_version::http_2};
    REQUIRE(req.method() == "CONNECT");
    REQUIRE(req.target().host() == "example.test");
    REQUIRE(req.target().scheme().empty());
    REQUIRE(req.target().path().empty());
}

TEST_CASE("http request modifiers") {
    using namespace rainy::networking::http;
    request_target target{};
    target.scheme("http");
    target.host("example.test");
    target.path("/");
    target.query("a=1");
    target.port(80);
    request req{"GET", target};
    req.method("HEAD");
    req.version(http_version::http_2);
    req.headers({{"Accept", "*/*"}});
    REQUIRE(req.method() == "HEAD");
    REQUIRE(req.target().host() == "example.test");
    REQUIRE(req.version() == http_version::http_2);
    REQUIRE(req.headers().size() == 1);
    req.headers({});
    REQUIRE(req.headers().empty());
}
