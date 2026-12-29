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
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/body.hpp>
#include <rainy/networking/http/fields.hpp>
#include <rainy/networking/http/message.hpp>
#include <rainy/networking/http/status.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Represents an HTTP response.
     *
     * @brief Owns its status, protocol version, headers, and body.
     *
     * \lang simp-chinese
     * @brief 表示 HTTP 响应。
     *
     * @brief 持有状态码、协议版本、头字段和响应体。
     */
    class RAINY_TOOLKIT_API response {
    public:
        using string_type = core::text::string;
        using header_type = header_field;
        using headers_type = header_fields;

        /**
         * \lang english
         * @brief Creates an empty HTTP/1.1 response with status 200.
         *
         * \lang simp-chinese
         * @brief 创建状态码为 200 的空 HTTP/1.1 响应。
         */
        response() = default;
        /**
         * \lang english
         * @brief Creates an empty response with the supplied status and version.
         *
         * \lang simp-chinese
         * @brief 按给定状态码和版本创建空响应。
         */
        explicit response(http_code status, http_version version = http_version::http_1_1) noexcept;

        /**
         * \lang english
         * @brief Sets the response status.
         *
         * \lang simp-chinese
         * @brief 设置响应状态码。
         */
        response &status(http_code value) noexcept;
        /**
         * \lang english
         * @brief Sets the response protocol version.
         *
         * \lang simp-chinese
         * @brief 设置响应的协议版本。
         */
        response &version(http_version value) noexcept;
        /**
         * \lang english
         * @brief Replaces all response headers.
         *
         * \lang simp-chinese
         * @brief 替换全部响应头字段。
         */
        response &headers(headers_type value) noexcept;
        /**
         * \lang english
         * @brief Appends a header and permits repeated field names.
         *
         * \lang simp-chinese
         * @brief 追加头字段并允许字段名重复。
         */
        response &header(core::text::string_view name, core::text::string_view value);
        /**
         * \lang english
         * @brief Copies the supplied bytes into the response body.
         *
         * \lang simp-chinese
         * @brief 将给定字节复制到响应体。
         */
        response &body(core::text::string_view value);

        /**
         * \lang english
         * @brief Replaces the existing body with a single-use source shared across copies.
         *
         * \lang simp-chinese
         * @brief 用仅能消费一次的源替换现有正文，副本共享该源。
         */
        response &source(body_source value);

        /**
         * \lang english
         * @brief Reports whether the object still has a streaming body.
         *
         * \lang simp-chinese
         * @brief 检查对象是否仍有流式正文。
         */
        RAINY_NODISCARD bool streaming() const noexcept;
        /**
         * \lang english
         * @brief Sets the Content-Type header and replaces the first match if present.
         *
         * \lang simp-chinese
         * @brief 设置 Content-Type 头字段，已有匹配时替换第一项。
         */
        response &content_type(core::text::string_view value);

        /**
         * \lang english
         * @brief Restores the default status and version and clears the headers and body.
         *
         * \lang simp-chinese
         * @brief 恢复默认状态码和版本，并清除响应头与响应体。
         */
        void clear() noexcept;
        /**
         * \lang english
         * @brief Exchanges all response state with another response.
         *
         * \lang simp-chinese
         * @brief 与另一个响应交换全部状态。
         */
        void swap(response &right) noexcept;

        /**
         * \lang english
         * @brief Returns the response status.
         *
         * \lang simp-chinese
         * @brief 返回响应状态码。
         */
        RAINY_NODISCARD http_code status() const noexcept;
        /**
         * \lang english
         * @brief Returns the response protocol version.
         *
         * \lang simp-chinese
         * @brief 返回响应的协议版本。
         */
        RAINY_NODISCARD http_version version() const noexcept;
        /**
         * \lang english
         * @brief Returns a reference to the response headers in stored order.
         *
         * \lang simp-chinese
         * @brief 按存储顺序返回响应头字段的引用。
         */
        RAINY_NODISCARD const headers_type &headers() const noexcept;
        /**
         * \lang english
         * @brief Returns a reference to the owned response body.
         *
         * \lang simp-chinese
         * @brief 返回响应所持有的响应体的引用。
         */
        RAINY_NODISCARD const string_type &body() const noexcept;
        /**
         * \lang english
         * @brief Returns the first Content-Type value or an empty string if absent.
         *
         * \lang simp-chinese
         * @brief 返回首个 Content-Type 值，缺失时返回空字符串。
         */
        RAINY_NODISCARD string_type content_type() const noexcept;

        /**
         * \lang english
         * @brief Creates a 200 OK response with the supplied body and headers.
         *
         * \lang simp-chinese
         * @brief 用给定响应体和头字段创建 200 OK 响应。
         */
        RAINY_NODISCARD static response ok(core::text::string_view body, headers_type headers = {}) noexcept;
        /**
         * \lang english
         * @brief Creates an empty 500 Internal Server Error response.
         *
         * \lang simp-chinese
         * @brief 创建空的 500 内部服务器错误响应。
         */
        RAINY_NODISCARD static response error() noexcept;

        rain_fn set_cookie(core::text::string_view name, core::text::string_view value, core::text::string_view attributes = {})
            -> response &;

    private:
        friend struct implements::body_access;
        http_code status_{http_code::ok};
        http_version version_{http_version::http_1_1};
        headers_type headers_;
        string_type body_;
        core::memory::shared_ptr<implements::body_stream> body_stream_;
    };

    /**
     * \lang english
     * @brief Exchanges two responses.
     *
     * @brief The exchange includes both bodies and all headers.
     *
     * \lang simp-chinese
     * @brief 交换两个响应。
     *
     * @brief 交换包含两个响应体及全部头字段。
     */
    RAINY_TOOLKIT_API void swap(response &left, response &right) noexcept;
}
#endif
