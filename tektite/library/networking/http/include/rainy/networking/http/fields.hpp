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
#ifndef RAINY_NETWORKING_HTTP_FIELDS_HPP
#define RAINY_NETWORKING_HTTP_FIELDS_HPP
#include <rainy/core/container/optional.hpp>
#include <rainy/networking/http/message.hpp>
#include <system_error>

namespace rainy::networking::http {
    using parameter_values = core::collections::vector<core::text::string>;
    struct form_part {
        core::text::string name;
        core::container::optional<core::text::string> filename;
        core::text::string content_type;
        core::text::string data;
    };
    using form_parts = core::collections::vector<form_part>;
    RAINY_TOOLKIT_API rain_fn url_encode(core::text::string_view input, bool form = false) -> core::text::string;
    RAINY_TOOLKIT_API rain_fn url_decode(core::text::string_view input, std::error_code &error, bool form = false)
        -> core::text::string;
    RAINY_TOOLKIT_API rain_fn parse_query(core::text::string_view query, std::error_code &error, bool form = false) -> header_fields;
    RAINY_TOOLKIT_API rain_fn encode_form(const header_fields &fields) -> core::text::string;
    RAINY_TOOLKIT_API rain_fn encode_multipart(const form_parts &parts, core::text::string_view boundary) -> core::text::string;
    RAINY_TOOLKIT_API rain_fn parse_multipart(core::text::string_view body, core::text::string_view content_type,
                                              std::error_code &error, std::size_t max_parts = 1024) -> form_parts;
}
#endif
