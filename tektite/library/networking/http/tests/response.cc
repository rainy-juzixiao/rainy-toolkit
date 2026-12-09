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
#include <rainy/networking/http/response.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("http response value semantics") {
    using namespace rainy::networking::http;

    response original{http_code::created};
    original.headers({{"Set-Cookie", "first=1"}, {"Set-Cookie", "second=2"}});
    original.body("payload");

    response copy = original;
    REQUIRE(copy.status() == http_code::created);
    REQUIRE(copy.version() == http_version::http_1_1);
    REQUIRE(copy.headers().size() == 2);
    REQUIRE(copy.headers()[0].value == "first=1");
    REQUIRE(copy.headers()[1].value == "second=2");
    REQUIRE(copy.body() == "payload");

    copy.status(http_code::accepted);
    copy.body("changed");
    REQUIRE(original.status() == http_code::created);
    REQUIRE(original.body() == "payload");

    swap(original, copy);
    REQUIRE(original.status() == http_code::accepted);
    REQUIRE(copy.status() == http_code::created);

    original.clear();
    REQUIRE(original.status() == http_code::ok);
    REQUIRE(original.version() == http_version::http_1_1);
    REQUIRE(original.headers().empty());
    REQUIRE(original.body().empty());
}

TEST_CASE("http2 response status") {
    using namespace rainy::networking::http;

    constexpr auto extension_status = static_cast<http_code>(471);
    response res{extension_status, http_version::http_2};
    REQUIRE(static_cast<unsigned short>(res.status()) == 471);
    REQUIRE(res.version() == http_version::http_2);
    REQUIRE(http_code_to_msg(res.status()).empty());

    res.headers({{"content-type", "text/plain"}});
    res.body("body");
    res = response{http_code::no_content, http_version::http_2};
    REQUIRE(res.status() == http_code::no_content);
    REQUIRE(res.version() == http_version::http_2);
    REQUIRE(res.headers().empty());
    REQUIRE(res.body().empty());
}

TEST_CASE("http response factories and content type") {
    using namespace rainy::networking::http;

    const auto success = response::ok("hello", {{"Content-Type", "text/plain"}});
    REQUIRE(success.status() == http_code::ok);
    REQUIRE(success.body() == "hello");
    REQUIRE(success.content_type() == "text/plain");

    const auto failure = response::error();
    REQUIRE(failure.status() == http_code::internal_server_error);
    REQUIRE(failure.body().empty());
    REQUIRE(failure.content_type().empty());

    response res{http_code::ok};
    res.content_type("text/html");
    REQUIRE(res.content_type() == "text/html");
    res.content_type("application/json"); // Replaces instead of appending.
    REQUIRE(res.content_type() == "application/json");
    REQUIRE(res.headers().size() == 1);

    response via_header{http_code::ok};
    via_header.header("content-type", "image/png");
    REQUIRE(via_header.content_type() == "image/png");
}
