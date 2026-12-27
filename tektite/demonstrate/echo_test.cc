#include <catch2/catch_test_macros.hpp>
#include "echo.hpp"

TEST_CASE("Echo returns user input as plain text", "[echo]") {
    using namespace rainy::networking::http;
    request_target target;
    target.path("/echo").query("q=<b>hello</b>");
    request req("GET", rainy::utility::move(target), http_version::http_1_1);
    response res;
    SECTION("GET") {
        res = rainy::demo::echo_get(req);
        CHECK(res.body() == "method=GET path=/echo query=q=<b>hello</b>\n");
    }
    SECTION("POST") {
        req.method("POST").body("<b>hello</b>");
        res = rainy::demo::echo_post(req);
        CHECK(res.body() == "<b>hello</b>\n");
    }
    CHECK(res.status() == http_code::ok);
    bool found = false;
    for (const auto &field : res.headers()) {
        if (field.name == "Content-Type") {
            CHECK(field.value == "text/plain; charset=utf-8");
            found = true;
        }
    }
    REQUIRE(found);
}
