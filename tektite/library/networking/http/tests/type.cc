#include <rainy/networking/http/type.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("http content type") {
    using namespace rainy::networking::http;
    STATIC_REQUIRE(content_type_to_str(content_type::text_html) == "text/html");
    STATIC_REQUIRE(content_type_to_str(content_type::text_plain) == "text/plain");
    STATIC_REQUIRE(content_type_to_str(content_type::application_json) == "application/json");
    STATIC_REQUIRE(content_type_to_str(content_type::application_x_www_form_urlencoded) == "application/x-www-form-urlencoded");
    STATIC_REQUIRE(content_type_to_str(content_type::multipart_form_data) == "multipart/form-data");
    STATIC_REQUIRE(content_type_to_str(content_type::unknown) == "");

    REQUIRE(string_to_content_type("text/plain") == content_type::text_plain);
    REQUIRE(string_to_content_type("application/x-www-form-urlencoded") == content_type::application_x_www_form_urlencoded);
    REQUIRE(string_to_content_type("multipart/form-data") == content_type::multipart_form_data);
    REQUIRE(string_to_content_type("NOT-A-TYPE") == content_type::unknown);

    // Parameters and ASCII case are tolerated.
    REQUIRE(string_to_content_type("TEXT/HTML; charset=utf-8") == content_type::text_html);
    REQUIRE(string_to_content_type("  application/json ; boundary=x") == content_type::application_json);
    REQUIRE(string_to_content_type("text/plain   ") == content_type::text_plain);
    REQUIRE(string_to_content_type("") == content_type::unknown);

    // Round trip: a known type survives str -> parse.
    REQUIRE(string_to_content_type(content_type_to_str(content_type::image_png)) == content_type::image_png);
    REQUIRE(string_to_content_type(content_type_to_str(content_type::application_json)) == content_type::application_json);
}
