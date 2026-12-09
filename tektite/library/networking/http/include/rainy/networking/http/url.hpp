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
#ifndef RAINY_NETWORKING_HTTP_URL_HPP
#define RAINY_NETWORKING_HTTP_URL_HPP
#include <rainy/networking/http/request.hpp>
#include <system_error>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Parses an HTTP(S) URL or an origin-relative path. Fragments are discarded.
     *
     * @brief On success, returns the decomposed request target and clears the error
     * code. On failure, returns an empty target and sets the error code.
     *
     * \lang simp-chinese
     * @brief 解析 HTTP(S) URL 或以斜杠开头的相对路径，忽略片段标识符。
     *
     * @brief 成功时返回分解后的请求目标并清除错误码；失败时返回空目标并设置错误码。
     */
    RAINY_NODISCARD RAINY_TOOLKIT_API request_target parse_url(core::text::string_view text, std::error_code &error);
}
#endif
