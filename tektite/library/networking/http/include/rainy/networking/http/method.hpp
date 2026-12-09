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
#ifndef RAINY_NETWORKING_HTTP_METHOD_HPP
#define RAINY_NETWORKING_HTTP_METHOD_HPP
#include <rainy/core/text/string_view.hpp>
#include <rainy/core/mechanism/pattern_matching.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Enumerates HTTP request methods.
     *
     * @brief Includes the standard methods plus an @c unknown value used when a
     * method cannot be recognized.
     *
     * \lang simp-chinese
     * @brief 枚举 HTTP 请求方法。
     *
     * @brief 包含标准方法，以及方法无法识别时使用的 @c unknown 值。
     */
    enum class request_method {
        get,
        head_,
        post_,
        put,
        delete_,
        patch,
        options,
        trace,
        connect,
        unknown
    };

    /**
     * \lang english
     * @brief Returns the method name for a request method.
     *
     * @brief Maps the given method to its uppercase name, or returns an empty view
     * for @c unknown.
     *
     * \lang simp-chinese
     * @brief 返回请求方法对应的方法名。
     *
     * @brief 将给定方法映射为大写名称，@c unknown 时返回空视图。
     */
    RAINY_NODISCARD constexpr core::text::string_view request_method_to_string(request_method method) noexcept {
        switch (method) {
            case request_method::get:
                return "GET";
            case request_method::head_:
                return "HEAD";
            case request_method::post_:
                return "POST";
            case request_method::put:
                return "PUT";
            case request_method::delete_:
                return "DELETE";
            case request_method::patch:
                return "PATCH";
            case request_method::options:
                return "OPTIONS";
            case request_method::trace:
                return "TRACE";
            case request_method::connect:
                return "CONNECT";
            case request_method::unknown:
                break;
        }
        return {};
    }

    /**
     * \lang english
     * @brief Parses a method name into a request method.
     *
     * @brief Matches the given string against the standard method names and returns
     * @c unknown when no match is found.
     *
     * \lang simp-chinese
     * @brief 将方法名解析为请求方法。
     *
     * @brief 将给定字符串与标准方法名匹配，无匹配时返回 @c unknown。
     */
    RAINY_NODISCARD constexpr request_method string_to_request_method(core::text::string_view str) noexcept {
        // clang-format off
        using namespace rainy::core::mechanism::pattern_matching;
        return match(str)(
            pattern | "GET" = [] {
                return request_method::get;
            },
            pattern | "HEAD" = [] {
                return request_method::head_;
            },
            pattern | "POST" =[] {
                return request_method::post_;
            },
            pattern | "PUT" =[] {
                return request_method::put;
            },
            pattern | "DELETE"=[] {
                return request_method::delete_;
            },
            pattern | "TRACE"  = [] {
                return request_method::trace;
            },
            pattern | "PATCH"=[] {
                return request_method::patch;
            },
            pattern | "OPTIONS"=[] {
                return request_method::options;
            },
            pattern | "CONNECT"=[] {
                return request_method::connect;
            },
            pattern | _ =[] {
                return request_method::unknown;
            }
        );
        // clang-format on
    }
}

#endif
