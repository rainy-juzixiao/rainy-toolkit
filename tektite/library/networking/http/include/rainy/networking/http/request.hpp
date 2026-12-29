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
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/body.hpp>
#include <rainy/networking/http/fields.hpp>
#include <rainy/networking/http/message.hpp>
#include <rainy/networking/http/result.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Specifies the form of a request target.
     *
     * \lang simp-chinese
     * @brief 指定请求目标的形式。
     */
    enum class request_target_form {
        origin,
        absolute,
        authority,
        asterisk
    };

    /**
     * \lang english
     * @brief Holds the decomposed components of an HTTP request target.
     *
     * @brief Stores the scheme, host, optional port, path, query, and target form,
     * and provides fluent setters plus accessors for each component.
     *
     * \lang simp-chinese
     * @brief 保存 HTTP 请求目标分解后的各个组成部分。
     *
     * @brief 保存协议、主机、可选端口、路径、查询串以及目标形式，
     * 并为每个组成部分提供链式设置函数和访问器。
     */
    class RAINY_TOOLKIT_API request_target {
    public:
        using string_type = core::text::string;
        using port_type = core::container::optional<unsigned short>;

        /**
         * \lang english
         * @brief Creates an empty request target.
         *
         * \lang simp-chinese
         * @brief 创建一个空的请求目标。
         */
        request_target() = default;

        /**
         * \lang english
         * @brief Sets the scheme.
         *
         * \lang simp-chinese
         * @brief 设置协议。
         */
        request_target &scheme(core::text::string_view value);

        /**
         * \lang english
         * @brief Sets the host.
         *
         * \lang simp-chinese
         * @brief 设置主机。
         */
        request_target &host(core::text::string_view value);

        /**
         * \lang english
         * @brief Sets the port.
         *
         * \lang simp-chinese
         * @brief 设置端口。
         */
        request_target &port(port_type value) noexcept;

        /**
         * \lang english
         * @brief Sets the path.
         *
         * \lang simp-chinese
         * @brief 设置路径。
         */
        request_target &path(core::text::string_view value);

        /**
         * \lang english
         * @brief Sets the query string.
         *
         * \lang simp-chinese
         * @brief 设置查询串。
         */
        request_target &query(core::text::string_view value);

        /**
         * \lang english
         * @brief Sets the target form.
         *
         * \lang simp-chinese
         * @brief 设置目标形式。
         */
        request_target &form(request_target_form value) noexcept;

        /**
         * \lang english
         * @brief Clears all components, resetting the target to its default state.
         *
         * \lang simp-chinese
         * @brief 清空所有组成部分，将目标重置为默认状态。
         */
        void clear() noexcept;

        /**
         * \lang english
         * @brief Swaps the contents with another request target.
         *
         * \lang simp-chinese
         * @brief 与另一个请求目标交换内容。
         */
        void swap(request_target &right) noexcept;

        /**
         * \lang english
         * @brief Returns the scheme.
         *
         * \lang simp-chinese
         * @brief 返回协议。
         */
        RAINY_NODISCARD const string_type &scheme() const noexcept;

        /**
         * \lang english
         * @brief Returns the host.
         *
         * \lang simp-chinese
         * @brief 返回主机。
         */
        RAINY_NODISCARD const string_type &host() const noexcept;

        /**
         * \lang english
         * @brief Returns the port.
         *
         * \lang simp-chinese
         * @brief 返回端口。
         */
        RAINY_NODISCARD const port_type &port() const noexcept;

        /**
         * \lang english
         * @brief Returns the path.
         *
         * \lang simp-chinese
         * @brief 返回路径。
         */
        RAINY_NODISCARD const string_type &path() const noexcept;

        /**
         * \lang english
         * @brief Returns the query string.
         *
         * \lang simp-chinese
         * @brief 返回查询串。
         */
        RAINY_NODISCARD const string_type &query() const noexcept;

        /**
         * \lang english
         * @brief Returns the target form.
         *
         * \lang simp-chinese
         * @brief 返回目标形式。
         */
        RAINY_NODISCARD request_target_form form() const noexcept;

    private:
        string_type scheme_;
        string_type host_;
        port_type port_;
        string_type path_;
        string_type query_;
        request_target_form form_{request_target_form::origin};
    };

    /**
     * \lang english
     * @brief Represents an HTTP request.
     *
     * @brief Holds the method, target, version, headers, body, and path parameters,
     * and provides accessors together with header and path-parameter lookup.
     *
     * \lang simp-chinese
     * @brief 表示一个 HTTP 请求。
     *
     * @brief 保存请求方法、目标、版本、头字段、请求体和路径参数，
     * 并提供访问器以及头字段和路径参数的查找功能。
     */
    class RAINY_TOOLKIT_API request {
    public:
        using string_type = core::text::string;
        using target_type = request_target;
        using header_type = header_field;
        using headers_type = header_fields;

        /**
         * \lang english
         * @brief Creates an empty request.
         *
         * \lang simp-chinese
         * @brief 创建一个空的请求。
         */
        request() = default;

        /**
         * \lang english
         * @brief Copies the request and shares any single-use body reader.
         *
         * \lang simp-chinese
         * @brief 复制请求并共享仅能消费一次的正文读取器。
         */
        request(const request &right);
        request &operator=(const request &right);

        /**
         * \lang english
         * @brief Moves the request including any buffered body.
         *
         * \lang simp-chinese
         * @brief 移动请求及其已缓冲的正文。
         */
        request(request &&right) noexcept = default;
        request &operator=(request &&right) noexcept = default;

        /**
         * \lang english
         * @brief Creates a request with the given method, target, and version.
         *
         * \lang simp-chinese
         * @brief 使用指定的方法、目标和版本创建请求。
         */
        request(core::text::string_view method, target_type target, http_version version = http_version::http_1_1);

        /**
         * \lang english
         * @brief Sets the method.
         *
         * \lang simp-chinese
         * @brief 设置请求方法。
         */
        request &method(core::text::string_view value);

        /**
         * \lang english
         * @brief Sets the target.
         *
         * \lang simp-chinese
         * @brief 设置请求目标。
         */
        request &target(target_type value) noexcept;

        /**
         * \lang english
         * @brief Sets the HTTP version.
         *
         * \lang simp-chinese
         * @brief 设置 HTTP 版本。
         */
        request &version(http_version value) noexcept;

        /**
         * \lang english
         * @brief Sets the header fields.
         *
         * \lang simp-chinese
         * @brief 设置头字段。
         */
        request &headers(headers_type value) noexcept;

        /**
         * \lang english
         * @brief Sets the body.
         *
         * \lang simp-chinese
         * @brief 设置请求体。
         */
        request &body(core::text::string_view value);

        /**
         * \lang english
         * @brief Replaces the existing body with a single-use source shared across copies.
         *
         * \lang simp-chinese
         * @brief 用仅能消费一次的源替换现有正文，副本共享该源。
         */
        request &source(body_source value);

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
         * @brief Reads the remaining request bytes into a sink during the handler call.
         *
         * \lang simp-chinese
         * @brief 在处理器调用期间将剩余请求正文交给接收回调。
         */
        result read_body(body_sink sink) const;

        /**
         * \lang english
         * @brief Returns an error from reading or buffering the request body.
         *
         * \lang simp-chinese
         * @brief 返回读取或缓冲请求正文时发生的错误。
         */
        RAINY_NODISCARD std::error_code body_error() const noexcept;

        /**
         * \lang english
         * @brief Clears all fields, resetting the request to its default state.
         *
         * \lang simp-chinese
         * @brief 清空所有字段，将请求重置为默认状态。
         */
        void clear() noexcept;

        /**
         * \lang english
         * @brief Swaps the contents with another request.
         *
         * \lang simp-chinese
         * @brief 与另一个请求交换内容。
         */
        void swap(request &right) noexcept;

        /**
         * \lang english
         * @brief Returns the method.
         *
         * \lang simp-chinese
         * @brief 返回请求方法。
         */
        RAINY_NODISCARD const string_type &method() const noexcept;

        /**
         * \lang english
         * @brief Returns the target.
         *
         * \lang simp-chinese
         * @brief 返回请求目标。
         */
        RAINY_NODISCARD const target_type &target() const noexcept;

        /**
         * \lang english
         * @brief Returns the HTTP version.
         *
         * \lang simp-chinese
         * @brief 返回 HTTP 版本。
         */
        RAINY_NODISCARD http_version version() const noexcept;

        /**
         * \lang english
         * @brief Returns the header fields.
         *
         * \lang simp-chinese
         * @brief 返回头字段。
         */
        RAINY_NODISCARD const headers_type &headers() const noexcept;

        /**
         * \lang english
         * @brief Buffers and returns the remaining body during the handler call.
         *
         * \lang simp-chinese
         * @brief 在处理器调用期间缓存并返回剩余请求体。
         */
        RAINY_NODISCARD const string_type &body() const noexcept;

        /**
         * \lang english
         * @brief Returns the first matching header, ignoring ASCII case, or an empty view.
         *
         * \lang simp-chinese
         * @brief 按 ASCII 大小写不敏感查找首个匹配的头字段，缺失时返回空视图。
         */
        RAINY_NODISCARD core::text::string_view header(core::text::string_view name) const noexcept;

        /**
         * \lang english
         * @brief Returns a named path parameter or an empty view.
         *
         * \lang simp-chinese
         * @brief 返回指定的路径参数，缺失时返回空视图。
         */
        RAINY_NODISCARD core::text::string_view path_param(core::text::string_view name) const noexcept;

        rain_fn query_param(core::text::string_view name) const -> core::container::optional<string_type>;
        rain_fn query_params(core::text::string_view name) const -> parameter_values;
        rain_fn has_query_param(core::text::string_view name) const -> bool;
        rain_fn cookie(core::text::string_view name) const -> core::container::optional<string_type>;
        rain_fn cookie(core::text::string_view name, core::text::string_view value) -> request &;
        rain_fn form(const header_fields &fields) -> request &;
        rain_fn multipart(const form_parts &parts, core::text::string_view boundary) -> request &;
        rain_fn form_param(core::text::string_view name) const -> core::container::optional<string_type>;
        rain_fn form_params(core::text::string_view name) const -> parameter_values;
        rain_fn file(core::text::string_view name) const -> core::container::optional<form_part>;
        rain_fn parts(std::error_code &error) const -> form_parts;

    private:
        friend struct implements::body_access;
        friend class server;

        headers_type path_params_;
        string_type method_;
        target_type target_;
        http_version version_{http_version::http_1_1};
        headers_type headers_;
        mutable string_type body_;
        core::memory::shared_ptr<implements::body_stream> body_stream_;
    };

    /**
     * \lang english
     * @brief Swaps two request targets.
     *
     * \lang simp-chinese
     * @brief 交换两个请求目标。
     */
    RAINY_TOOLKIT_API void swap(request_target &left, request_target &right) noexcept;

    /**
     * \lang english
     * @brief Swaps two requests.
     *
     * \lang simp-chinese
     * @brief 交换两个请求。
     */
    RAINY_TOOLKIT_API void swap(request &left, request &right) noexcept;
}
#endif
