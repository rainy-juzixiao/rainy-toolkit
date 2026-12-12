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
#ifndef RAINY_NETWORKING_HTTP_MESSAGE_HPP
#define RAINY_NETWORKING_HTTP_MESSAGE_HPP
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/text/string.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Identifies the HTTP version of a message.
     *
     * @brief The version describes the wire protocol used for this message.
     *
     * \lang simp-chinese
     * @brief 标识 HTTP 消息的版本。
     *
     * @brief 该版本表示此消息使用的传输协议。
     */
    enum class http_version {
        http_1_0,
        http_1_1,
        http_2,
        /**
         * \lang english
         * @brief HTTP/3.
         *
         * \lang simp-chinese
         * @brief HTTP/3 版本。
         */
        http_3
    };

    /**
     * \lang english
     * @brief Stores an HTTP header field.
     *
     * @brief The field retains the supplied spelling and value.
     *
     * \lang simp-chinese
     * @brief 保存 HTTP 头字段。
     *
     * @brief 保留字段名的原始拼写和字段值。
     */
    struct header_field {
        core::text::string name;
        core::text::string value;
    };

    using header_fields = core::collections::vector<header_field>;

}
#endif
