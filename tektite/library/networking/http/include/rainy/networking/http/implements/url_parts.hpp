#ifndef RAINY_NETWORKING_HTTP_URL_PARTS_HPP
#define RAINY_NETWORKING_HTTP_URL_PARTS_HPP
#include <rainy/networking/http/url.hpp>

namespace rainy::networking::http::implements {
    bool ascii_iequals(core::text::string_view left, core::text::string_view right) noexcept;
    bool parse_decimal(core::text::string_view text, std::size_t &value) noexcept;
    bool is_scheme(core::text::string_view value) noexcept;
    bool parse_authority(core::text::string_view text, request_target &target, std::error_code &error);
    bool is_target_text(core::text::string_view value) noexcept;
}
#endif
