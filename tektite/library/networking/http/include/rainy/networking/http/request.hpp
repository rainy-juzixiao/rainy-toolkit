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
#ifndef RAINY_NETWORKING_HTTP_REQUEST_HPP
#define RAINY_NETWORKING_HTTP_REQUEST_HPP
#include <rainy/core/container/optional.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/message.hpp>

namespace rainy::networking::http {
    enum class request_target_form {
        origin,
        absolute,
        authority,
        asterisk
    };

    class RAINY_TOOLKIT_API request_target {
    public:
        using string_type = core::text::string;
        using port_type = core::container::optional<unsigned short>;

        request_target() = default;
        request_target &scheme(core::text::string_view value);
        request_target &host(core::text::string_view value);
        request_target &port(port_type value) noexcept;
        request_target &path(core::text::string_view value);
        request_target &query(core::text::string_view value);
        request_target &form(request_target_form value) noexcept;
        void clear() noexcept;
        void swap(request_target &right) noexcept;

        RAINY_NODISCARD const string_type &scheme() const noexcept;
        RAINY_NODISCARD const string_type &host() const noexcept;
        RAINY_NODISCARD const port_type &port() const noexcept;
        RAINY_NODISCARD const string_type &path() const noexcept;
        RAINY_NODISCARD const string_type &query() const noexcept;
        RAINY_NODISCARD request_target_form form() const noexcept;

    private:
        string_type scheme_;
        string_type host_;
        port_type port_;
        string_type path_;
        string_type query_;
        request_target_form form_{request_target_form::origin};
    };

    class RAINY_TOOLKIT_API request {
    public:
        using string_type = core::text::string;
        using target_type = request_target;
        using header_type = header_field;
        using headers_type = header_fields;

        request() = default;
        request(core::text::string_view method, target_type target, http_version version = http_version::http_1_1);

        request &method(core::text::string_view value);
        request &target(target_type value) noexcept;
        request &version(http_version value) noexcept;
        request &headers(headers_type value) noexcept;
        request &body(core::text::string_view value);
        void clear() noexcept;
        void swap(request &right) noexcept;

        RAINY_NODISCARD const string_type &method() const noexcept;
        RAINY_NODISCARD const target_type &target() const noexcept;
        RAINY_NODISCARD http_version version() const noexcept;
        RAINY_NODISCARD const headers_type &headers() const noexcept;
        RAINY_NODISCARD const string_type &body() const noexcept;

        /** @brief Returns the first matching header, ignoring ASCII case, or an empty view.
         *  @brief 按 ASCII 大小写不敏感查找首个匹配的头字段，缺失时返回空视图。
         */
        RAINY_NODISCARD core::text::string_view header(core::text::string_view name) const noexcept;

        /** @brief Returns a named path parameter or an empty view.
         *  @brief 返回指定的路径参数，缺失时返回空视图。
         */
        RAINY_NODISCARD core::text::string_view path_param(core::text::string_view name) const noexcept;

    private:
        friend class server;

        headers_type path_params_;
        string_type method_;
        target_type target_;
        http_version version_{http_version::http_1_1};
        headers_type headers_;
        string_type body_;
    };

    RAINY_TOOLKIT_API void swap(request_target &left, request_target &right) noexcept;
    RAINY_TOOLKIT_API void swap(request &left, request &right) noexcept;
}
#endif
