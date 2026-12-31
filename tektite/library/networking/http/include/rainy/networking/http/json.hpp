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
#ifndef RAINY_NETWORKING_HTTP_JSON_HPP
#define RAINY_NETWORKING_HTTP_JSON_HPP
#include <new>
#include <rainy/core/container/optional.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/foundation/willow/document.hpp>
#include <rainy/foundation/willow/json.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/response.hpp>
#include <rainy/networking/http/result.hpp>
#include <system_error>

namespace rainy::networking::http::implements {
    RAINY_NODISCARD RAINY_INLINE rain_fn json_view(const core::text::string &value) noexcept -> core::text::string_view {
        return {value.data(), value.size()};
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn json_trim_ows(const core::text::string_view value) noexcept -> core::text::string_view {
        auto result = value;
        while (!result.empty() && (result.front() == ' ' || result.front() == '\t')) {
            result = result.substr(1);
        }
        while (!result.empty() && (result.back() == ' ' || result.back() == '\t')) {
            result = result.substr(0, result.size() - 1);
        }
        return result;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn json_ascii_iequals(const core::text::string_view left,
                                                            const core::text::string_view right) noexcept -> bool {
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t index = 0; index < left.size(); ++index) {
            auto lhs = left[index];
            auto rhs = right[index];
            if (lhs >= 'A' && lhs <= 'Z') {
                lhs = static_cast<char>(lhs - 'A' + 'a');
            }
            if (rhs >= 'A' && rhs <= 'Z') {
                rhs = static_cast<char>(rhs - 'A' + 'a');
            }
            if (lhs != rhs) {
                return false;
            }
        }
        return true;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn json_valid_utf8(const core::text::string_view text) noexcept -> bool {
        const auto *data = text.data();
        const auto size = text.size();
        std::size_t index = 0;
        while (index < size) {
            const auto first = static_cast<unsigned char>(data[index]);
            if (first <= 0x7F) {
                ++index;
                continue;
            }
            std::size_t trailing = 0;
            unsigned int minimum = 0;
            if ((first & 0xE0) == 0xC0) {
                trailing = 1;
                minimum = 0x80;
            } else if ((first & 0xF0) == 0xE0) {
                trailing = 2;
                minimum = 0x800;
            } else if ((first & 0xF8) == 0xF0) {
                trailing = 3;
                minimum = 0x10000;
            } else {
                return false;
            }
            if (size - index <= trailing) {
                return false;
            }
            unsigned int codepoint = first & (0xFF >> (trailing + 2));
            for (std::size_t offset = 1; offset <= trailing; ++offset) {
                const auto next = static_cast<unsigned char>(data[index + offset]);
                if ((next & 0xC0) != 0x80) {
                    return false;
                }
                codepoint = (codepoint << 6) | (next & 0x3F);
            }
            if (codepoint < minimum || codepoint > 0x10FFFF || (codepoint >= 0xD800 && codepoint <= 0xDFFF)) {
                return false;
            }
            index += trailing + 1;
        }
        return true;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn json_media_type_valid(const core::text::string_view header) noexcept -> bool {
        const auto value = json_trim_ows(header);
        if (value.empty()) {
            return false;
        }
        const auto separator = value.find(';');
        const auto media = json_trim_ows(value.substr(0, separator));
        const auto slash = media.find('/');
        if (slash == core::text::string_view::npos || slash == 0 || slash + 1 >= media.size() ||
            media.find('/', slash + 1) != core::text::string_view::npos) {
            return false;
        }
        const auto type = media.substr(0, slash);
        const auto subtype = media.substr(slash + 1);
        if (!json_ascii_iequals(type, "application")) {
            return false;
        }
        if (!json_ascii_iequals(subtype, "json")) {
            if (subtype.size() <= 5 || !json_ascii_iequals(subtype.substr(subtype.size() - 5), "+json")) {
                return false;
            }
        }
        if (separator == core::text::string_view::npos) {
            return true;
        }
        auto remaining = value.substr(separator + 1);
        for (;;) {
            const auto next = remaining.find(';');
            const auto parameter = json_trim_ows(remaining.substr(0, next));
            const auto equals = parameter.find('=');
            if (parameter.empty() || equals == core::text::string_view::npos || equals == 0 || equals + 1 >= parameter.size()) {
                return false;
            }
            const auto name = json_trim_ows(parameter.substr(0, equals));
            auto parameter_value = json_trim_ows(parameter.substr(equals + 1));
            if (parameter_value.size() >= 2 && parameter_value.front() == '"' && parameter_value.back() == '"') {
                parameter_value = parameter_value.substr(1, parameter_value.size() - 2);
            }
            if (json_ascii_iequals(name, "charset")) {
                if (!json_ascii_iequals(parameter_value, "utf-8") && !json_ascii_iequals(parameter_value, "utf8")) {
                    return false;
                }
            }
            if (next == core::text::string_view::npos) {
                return true;
            }
            remaining = remaining.substr(next + 1);
        }
    }
}

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Serializes a Willow document into a JSON response.
     *
     * @brief Sets Content-Type to application/json and uses the supplied status. Serialization
     * exceptions are not converted into an empty response.
     *
     * \lang simp-chinese
     * @brief 将 Willow 文档序列化为 JSON 响应。
     *
     * @brief 将 Content-Type 设置为 application/json，并使用给定状态码。序列化异常不会转换为空响应。
     */
    RAINY_NODISCARD RAINY_INLINE rain_fn json_response(const foundation::willow::document &value, http_code status = http_code::ok)
        -> response {
        response reply{status};
        reply.content_type("application/json");
        reply.body(foundation::willow::json::dump(value));
        return reply;
    }

    /**
     * \lang english
     * @brief Serializes a parsed Willow JSON facade into a JSON response.
     *
     * \lang simp-chinese
     * @brief 将已解析的 Willow JSON facade 序列化为 JSON 响应。
     */
    RAINY_NODISCARD RAINY_INLINE rain_fn json_response(const foundation::willow::json::facade<foundation::willow::document> &value,
                                                       http_code status = http_code::ok) -> response {
        return json_response(value.as_document(), status);
    }

    /**
     * \lang english
     * @brief Reads a JSON document from a request body.
     *
     * @brief Accepts application/json, application/*+json, and a UTF-8 charset parameter. Invalid
     * media types, invalid UTF-8, empty bodies, and parser errors clear the optional and set
     * error to invalid_argument. Body stream errors are propagated. The request body is consumed
     * through the existing single-use request body path and remains cached by request::body.
     *
     * \lang simp-chinese
     * @brief 从请求正文读取 JSON 文档。
     *
     * @brief 接受 application/json、application/*+json 以及 UTF-8 charset 参数。媒体类型错误、
     * 非法 UTF-8、空正文和解析错误会返回空 optional 并将 error 设为 invalid_argument；正文流错误
     * 原样传播。请求正文通过既有单次消费路径读取，并由 request::body 缓存。
     */
    RAINY_NODISCARD RAINY_INLINE rain_fn read_json(const request &value, std::error_code &error)
        -> core::container::optional<foundation::willow::document> {
        error.clear();
        if (!implements::json_media_type_valid(value.header("Content-Type"))) {
            error = std::make_error_code(std::errc::invalid_argument);
            return core::container::nullopt;
        }
        const auto &body = value.body();
        if (const auto body_error = value.body_error()) {
            error = body_error;
            return core::container::nullopt;
        }
        if (body.empty() || !implements::json_valid_utf8(implements::json_view(body))) {
            error = std::make_error_code(std::errc::invalid_argument);
            return core::container::nullopt;
        }
        try {
            auto parsed = foundation::willow::json::parse<foundation::willow::document>(body);
            return parsed.as_document();
        } catch (const std::bad_alloc &) {
            error = std::make_error_code(std::errc::not_enough_memory);
        } catch (...) {
            error = std::make_error_code(std::errc::invalid_argument);
        }
        return core::container::nullopt;
    }

    /**
     * \lang english
     * @brief Posts a Willow document as application/json.
     *
     * @brief Serialization failures are returned as an error result before sending.
     *
     * \lang simp-chinese
     * @brief 以 application/json 提交 Willow 文档。
     *
     * @brief 序列化失败会在发送前作为错误 result 返回。
     */
    RAINY_NODISCARD RAINY_INLINE rain_fn post_json(client &agent, core::text::string_view url,
                                                   const foundation::willow::document &value) -> result {
        core::text::string payload;
        try {
            payload = foundation::willow::json::dump(value);
        } catch (const std::bad_alloc &) {
            return result{std::make_error_code(std::errc::not_enough_memory)};
        } catch (...) {
            return result{std::make_error_code(std::errc::invalid_argument)};
        }
        return agent.post(url, implements::json_view(payload), "application/json");
    }

    /**
     * \lang english
     * @brief Posts a parsed Willow JSON facade as application/json.
     *
     * \lang simp-chinese
     * @brief 以 application/json 提交已解析的 Willow JSON facade。
     */
    RAINY_NODISCARD RAINY_INLINE rain_fn post_json(client &agent, core::text::string_view url,
                                                   const foundation::willow::json::facade<foundation::willow::document> &value)
        -> result {
        return post_json(agent, url, value.as_document());
    }
}
#endif
