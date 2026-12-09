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
#ifndef RAINY_NETWORKING_HTTP_RESPONSE_HPP
#define RAINY_NETWORKING_HTTP_RESPONSE_HPP
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/message.hpp>
#include <rainy/networking/http/status.hpp>

namespace rainy::networking::http {
    class RAINY_TOOLKIT_API response {
    public:
        using string_type = core::text::string;
        using header_type = header_field;
        using headers_type = header_fields;

        response() = default;
        explicit response(http_code status, http_version version = http_version::http_1_1) noexcept;

        response &status(http_code value) noexcept;
        response &version(http_version value) noexcept;
        response &headers(headers_type value) noexcept;
        /**
         *  @brief Adds a response header. Repeated names are allowed.
         *  @brief 添加响应头字段，允许重复字段名。
         */
        response &header(core::text::string_view name, core::text::string_view value);
        response &body(core::text::string_view value);
        /**
         *  @brief Sets the Content-Type header, replacing an existing one.
         *  @brief 设置 Content-Type 头字段，替换已有的同名字段。
         */
        response &content_type(core::text::string_view value);

        void clear() noexcept;
        void swap(response &right) noexcept;

        RAINY_NODISCARD http_code status() const noexcept;
        RAINY_NODISCARD http_version version() const noexcept;
        RAINY_NODISCARD const headers_type &headers() const noexcept;
        RAINY_NODISCARD const string_type &body() const noexcept;
        /**
         *  @brief Returns the Content-Type header value, or an empty string.
         *  @brief 返回 Content-Type 头字段的值，缺失时返回空字符串。
         */
        RAINY_NODISCARD string_type content_type() const noexcept;

        /**
         *  @brief Creates a 200 OK response carrying the given body and headers.
         *  @brief 创建携带给定请求体和头字段的 200 OK 响应。
         */
        RAINY_NODISCARD static response ok(core::text::string_view body, headers_type headers = {}) noexcept;
        /**
         *  @brief Creates a 500 Internal Server Error response.
         *  @brief 创建 500 内部服务器错误响应。
         */
        RAINY_NODISCARD static response error() noexcept;

    private:
        http_code status_{http_code::ok};
        http_version version_{http_version::http_1_1};
        headers_type headers_;
        string_type body_;
    };

    RAINY_TOOLKIT_API void swap(response &left, response &right) noexcept;
}
#endif
