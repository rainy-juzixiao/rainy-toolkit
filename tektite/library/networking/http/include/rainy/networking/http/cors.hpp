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
#ifndef RAINY_NETWORKING_HTTP_CORS_HPP
#define RAINY_NETWORKING_HTTP_CORS_HPP
#include <chrono>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/diagnostics/exceptions.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/server.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Configures a small CORS middleware for server.use.
     *
     * @brief Allowed origins form an explicit whitelist; "*" matches every origin. Credentials
     * cannot be enabled together with any wildcard entry. Preflight handling is disabled unless
     * handle_preflight is set.
     *
     * \lang simp-chinese
     * @brief 配置供 server.use 使用的小型 CORS 中间件。
     *
     * @brief allowed_origins 是显式白名单，"*" 匹配所有 Origin。启用凭据时不得同时出现任何通配项。
     * 除非设置 handle_preflight，否则不拦截预检请求。
     */
    struct cors_options {
        /**
         * \lang english
         * @brief Explicit origin whitelist. A single "*" entry allows every origin.
         *
         * \lang simp-chinese
         * @brief 显式 Origin 白名单。单项 "*" 表示允许所有 Origin。
         */
        core::collections::vector<core::text::string> allowed_origins;

        /**
         * \lang english
         * @brief Adds Access-Control-Allow-Credentials when true.
         *
         * \lang simp-chinese
         * @brief 为 true 时输出 Access-Control-Allow-Credentials。
         */
        bool allow_credentials{false};

        /**
         * \lang english
         * @brief Methods accepted in preflight requests and advertised to browsers.
         *
         * \lang simp-chinese
         * @brief 预检请求接受并通告给浏览器的方法。
         */
        core::collections::vector<core::text::string> allowed_methods;

        /**
         * \lang english
         * @brief Request headers accepted in preflight requests and advertised to browsers.
         *
         * \lang simp-chinese
         * @brief 预检请求接受并通告给浏览器的请求头。
         */
        core::collections::vector<core::text::string> allowed_headers;

        /**
         * \lang english
         * @brief Response headers exposed to browser scripts on actual requests.
         *
         * \lang simp-chinese
         * @brief 在实际响应中向浏览器脚本暴露的响应头。
         */
        core::collections::vector<core::text::string> exposed_headers;

        /**
         * \lang english
         * @brief Preflight cache lifetime. Zero omits Access-Control-Max-Age.
         *
         * \lang simp-chinese
         * @brief 预检缓存时间。零不输出 Access-Control-Max-Age。
         */
        std::chrono::seconds max_age{0};

        /**
         * \lang english
         * @brief Explicitly enables short-circuiting OPTIONS preflight requests.
         *
         * \lang simp-chinese
         * @brief 显式启用对 OPTIONS 预检请求的短路处理。
         */
        bool handle_preflight{false};
    };
}

namespace rainy::networking::http::implements {
    RAINY_NODISCARD RAINY_INLINE rain_fn cors_view(const core::text::string &value) noexcept -> core::text::string_view {
        return {value.data(), value.size()};
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_trim_ows(const core::text::string_view value) noexcept -> core::text::string_view {
        auto result = value;
        while (!result.empty() && (result.front() == ' ' || result.front() == '\t')) {
            result = result.substr(1);
        }
        while (!result.empty() && (result.back() == ' ' || result.back() == '\t')) {
            result = result.substr(0, result.size() - 1);
        }
        return result;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_ascii_iequals(const core::text::string_view left,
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

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_origin_is_wildcard(const cors_options &options) noexcept -> bool {
        for (const auto &origin: options.allowed_origins) {
            if (cors_trim_ows(cors_view(origin)) == "*") {
                return true;
            }
        }
        return false;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_origin_allowed(const cors_options &options,
                                                             const core::text::string_view origin) noexcept -> bool {
        for (const auto &candidate: options.allowed_origins) {
            const auto allowed = cors_trim_ows(cors_view(candidate));
            if (allowed == "*" || allowed == origin) {
                return true;
            }
        }
        return false;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_contains_token(const core::collections::vector<core::text::string> &values,
                                                             const core::text::string_view token) noexcept -> bool {
        for (const auto &value: values) {
            if (cors_ascii_iequals(cors_trim_ows(cors_view(value)), token)) {
                return true;
            }
        }
        return false;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_headers_allowed(const core::collections::vector<core::text::string> &allowed,
                                                              const core::text::string_view requested) noexcept -> bool {
        auto remaining = requested;
        for (;;) {
            const auto separator = remaining.find(',');
            const auto token = cors_trim_ows(remaining.substr(0, separator));
            if (!token.empty() && !cors_contains_token(allowed, token)) {
                return false;
            }
            if (separator == core::text::string_view::npos) {
                return true;
            }
            remaining = remaining.substr(separator + 1);
        }
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_preflight_allowed(const request &message, const cors_options &options,
                                                                core::text::string_view method) noexcept -> bool {
        bool accepted = false;
        for (const auto &candidate: options.allowed_methods) {
            if (cors_trim_ows(cors_view(candidate)) == method) {
                accepted = true;
                break;
            }
        }
        if (!accepted) {
            return false;
        }
        bool saw_method = false;
        for (const auto &field: message.headers()) {
            if (cors_ascii_iequals(field.name, "Access-Control-Request-Method")) {
                if (saw_method) {
                    return false;
                }
                saw_method = true;
            } else if (cors_ascii_iequals(field.name, "Access-Control-Request-Headers") &&
                       !cors_headers_allowed(options.allowed_headers, field.value)) {
                return false;
            }
        }
        return true;
    }

    RAINY_NODISCARD RAINY_INLINE rain_fn cors_join(const core::collections::vector<core::text::string> &values,
                                                   const core::text::string_view separator) -> core::text::string {
        core::text::string result;
        for (const auto &value: values) {
            if (!result.empty()) {
                result += separator;
            }
            result += value;
        }
        return result;
    }

    RAINY_INLINE rain_fn cors_add_origin(response &reply, const cors_options &options, const core::text::string_view origin,
                                         const bool wildcard) -> void {
        if (wildcard) {
            reply.header("Access-Control-Allow-Origin", "*");
        } else {
            reply.header("Access-Control-Allow-Origin", origin);
            reply.header("Vary", "Origin");
        }
        if (options.allow_credentials) {
            reply.header("Access-Control-Allow-Credentials", "true");
        }
    }

    RAINY_INLINE rain_fn cors_validate(const cors_options &options) -> void {
        if (options.allow_credentials && cors_origin_is_wildcard(options)) {
            throw core::exceptions::logic::logic_error("CORS credentials cannot be combined with a wildcard origin");
        }
        const auto validate = [&](const core::collections::vector<core::text::string> &values) {
            for (const auto &value: values) {
                const auto token = cors_trim_ows(cors_view(value));
                if (token.empty() || token.find_first_of(", \t\r\n") != core::text::string_view::npos ||
                    (options.allow_credentials && token == "*")) {
                    throw core::exceptions::logic::logic_error("Invalid CORS method or header entry");
                }
            }
        };
        validate(options.allowed_methods);
        validate(options.allowed_headers);
        validate(options.exposed_headers);
    }
}

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Creates a CORS middleware from an explicit configuration.
     *
     * @brief Throws core::exceptions::logic::logic_error when credentials are combined with any
     * wildcard entry. The returned middleware never invokes the next handler for a handled
     * preflight request.
     *
     * \lang simp-chinese
     * @brief 使用显式配置创建 CORS 中间件。
     *
     * @brief 凭据与任意通配项组合时抛出 core::exceptions::logic::logic_error。已处理的预检请求
     * 不会调用后续处理器。
     */
    RAINY_NODISCARD RAINY_INLINE rain_fn cors(cors_options options) -> server::middleware {
        implements::cors_validate(options);
        return server::middleware(
            [options = utility::move(options)](const request &message, const server::next_handler &next) -> response {
                const auto origin = implements::cors_trim_ows(message.header("Origin"));
                if (origin.empty()) {
                    return next();
                }
                bool seen_origin = false;
                for (const auto &field: message.headers()) {
                    if (implements::cors_ascii_iequals(field.name, "Origin")) {
                        if (seen_origin) {
                            return response{http_code::bad_request};
                        }
                        seen_origin = true;
                    }
                }
                const bool wildcard = implements::cors_origin_is_wildcard(options);
                const bool allowed = implements::cors_origin_allowed(options, origin);
                const auto requested_method = implements::cors_trim_ows(message.header("Access-Control-Request-Method"));
                const bool preflight = options.handle_preflight && message.method() == "OPTIONS" && !requested_method.empty();
                if (preflight) {
                    if (!allowed || !implements::cors_preflight_allowed(message, options, requested_method)) {
                        response denied{http_code::forbidden};
                        if (!wildcard) {
                            denied.header("Vary", "Origin");
                        }
                        return denied;
                    }
                    response reply{http_code::no_content};
                    implements::cors_add_origin(reply, options, origin, wildcard);
                    reply.header("Access-Control-Allow-Methods", implements::cors_join(options.allowed_methods, ", "));
                    if (!options.allowed_headers.empty()) {
                        reply.header("Access-Control-Allow-Headers", implements::cors_join(options.allowed_headers, ", "));
                    }
                    if (options.max_age.count() > 0) {
                        char digits[24];
                        const auto converted = core::text::to_chars(digits, digits + sizeof(digits), options.max_age.count());
                        reply.header("Access-Control-Max-Age",
                                     core::text::string_view(digits, static_cast<std::size_t>(converted.ptr - digits)));
                    }
                    return reply;
                }
                response reply = next();
                if (!wildcard && !allowed) {
                    reply.header("Vary", "Origin");
                }
                if (!allowed) {
                    return reply;
                }
                implements::cors_add_origin(reply, options, origin, wildcard);
                if (!options.exposed_headers.empty()) {
                    reply.header("Access-Control-Expose-Headers", implements::cors_join(options.exposed_headers, ", "));
                }
                return reply;
            });
    }
}
#endif
