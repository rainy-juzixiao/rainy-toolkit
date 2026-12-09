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
