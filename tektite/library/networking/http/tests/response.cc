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
