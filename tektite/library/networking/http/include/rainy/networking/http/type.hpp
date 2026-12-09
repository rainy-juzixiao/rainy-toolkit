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
#ifndef RAINY_NETWORKING_HTTP_TYPE_HPP
#define RAINY_NETWORKING_HTTP_TYPE_HPP
#include <rainy/core/text/string_view.hpp>
#include <rainy/core/mechanism/pattern_matching.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Enumerates common HTTP content (media) types.
     *
     * @brief Includes the most frequently used media types plus an @c unknown value
     * used when a type cannot be recognized.
     *
     * \lang simp-chinese
     * @brief 枚举常见的 HTTP 内容（媒体）类型。
     *
     * @brief 包含最常用的媒体类型，以及类型无法识别时使用的 @c unknown 值。
     */
    enum class content_type {
        text_html,
        text_plain,
        text_css,
        text_javascript,

        application_javascript,
        application_json,
        application_xml,
        application_x_www_form_urlencoded,
        application_octet_stream,

        image_jpeg,
        image_png,
        image_gif,

        audio_mpeg,
        video_mp4,

        multipart_form_data,

        unknown
    };

    /**
     * \lang english
     * @brief Returns the media type string for a content type.
     *
     * @brief Maps the given content type to its media type, or returns an empty view
     * for @c unknown.
     *
     * \lang simp-chinese
     * @brief 返回内容类型对应的媒体类型字符串。
     *
     * @brief 将给定内容类型映射为其媒体类型，@c unknown 时返回空视图。
     */
    RAINY_NODISCARD constexpr core::text::string_view content_type_to_str(content_type type) noexcept {
        switch (type) {
            case content_type::text_html:
                return "text/html";
            case content_type::text_plain:
                return "text/plain";
            case content_type::text_css:
                return "text/css";
            case content_type::text_javascript:
                return "text/javascript";
            case content_type::application_javascript:
                return "application/javascript";
            case content_type::application_json:
                return "application/json";
            case content_type::application_xml:
                return "application/xml";
            case content_type::application_x_www_form_urlencoded:
                return "application/x-www-form-urlencoded";
            case content_type::application_octet_stream:
                return "application/octet-stream";
            case content_type::image_jpeg:
                return "image/jpeg";
            case content_type::image_png:
                return "image/png";
            case content_type::image_gif:
                return "image/gif";
            case content_type::audio_mpeg:
                return "audio/mpeg";
            case content_type::video_mp4:
                return "video/mp4";
            case content_type::multipart_form_data:
                return "multipart/form-data";
            case content_type::unknown:
                break;
        }
        return {};
    }

    /**
     * \lang english
     * @brief Parses a media type string into a content type.
     *
     * @brief Matches the given string against the known media types, ignoring ASCII
     * case and any parameters following the first @c ';' separator, and returns
     * @c unknown when no match is found.
     *
     * \lang simp-chinese
     * @brief 将媒体类型字符串解析为内容类型。
     *
     * @brief 将给定字符串与已知媒体类型匹配，忽略 ASCII 大小写以及首个 @c ';'
     * 之后的参数，无匹配时返回 @c unknown。
     */
    RAINY_NODISCARD constexpr content_type string_to_content_type(core::text::string_view str) noexcept {
        // Normalize the media type: skip leading whitespace, cut off parameters
        // at the first ';', fold ASCII case, and trim trailing whitespace, so
        // that header values like "Text/HTML; charset=utf-8" are accepted.
        // The longest known media type is 33 characters; 96 leaves headroom.
        char buffer[96] = {};
        std::size_t size = 0;
        std::size_t pos = 0;
        while (pos < str.size() && (str[pos] == ' ' || str[pos] == '\t')) {
            ++pos;
        }
        while (pos < str.size() && str[pos] != ';' && size + 1 < sizeof(buffer)) {
            char ch = str[pos];
            if (ch >= 'A' && ch <= 'Z') {
                ch = static_cast<char>(ch + ('a' - 'A'));
            }
            buffer[size++] = ch;
            ++pos;
        }
        while (size > 0 && (buffer[size - 1] == ' ' || buffer[size - 1] == '\t')) {
            --size;
        }
        const core::text::string_view normalized{buffer, size};
        // clang-format off
        using namespace rainy::core::mechanism::pattern_matching;
        return match(normalized)(
            pattern | "text/html" = [] {
                return content_type::text_html;
            },
            pattern | "text/plain" = [] {
                return content_type::text_plain;
            },
            pattern | "text/css" = [] {
                return content_type::text_css;
            },
            pattern | "text/javascript" = [] {
                return content_type::text_javascript;
            },
            pattern | "application/javascript" = [] {
                return content_type::application_javascript;
            },
            pattern | "application/json" = [] {
                return content_type::application_json;
            },
            pattern | "application/xml" = [] {
                return content_type::application_xml;
            },
            pattern | "application/x-www-form-urlencoded" = [] {
                return content_type::application_x_www_form_urlencoded;
            },
            pattern | "application/octet-stream" = [] {
                return content_type::application_octet_stream;
            },
            pattern | "image/jpeg" = [] {
                return content_type::image_jpeg;
            },
            pattern | "image/png" = [] {
                return content_type::image_png;
            },
            pattern | "image/gif" = [] {
                return content_type::image_gif;
            },
            pattern | "audio/mpeg" = [] {
                return content_type::audio_mpeg;
            },
            pattern | "video/mp4" = [] {
                return content_type::video_mp4;
            },
            pattern | "multipart/form-data" = [] {
                return content_type::multipart_form_data;
            },
            pattern | _ =[] {
                return content_type::unknown;
            }
        );
        // clang-format on
    }
}

#endif
