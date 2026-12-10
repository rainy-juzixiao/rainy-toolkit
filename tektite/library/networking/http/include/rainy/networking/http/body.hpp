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
#ifndef RAINY_NETWORKING_HTTP_BODY_HPP
#define RAINY_NETWORKING_HTTP_BODY_HPP

#include <cstddef>
#include <system_error>
#include <rainy/core/functional/delegate.hpp>
#include <rainy/core/text/string.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Appends at most the requested number of bytes to an empty buffer.
     *
     * @brief An empty successful result ends the body. The callback must return promptly and must not throw.
     *
     * \lang simp-chinese
     * @brief 向空缓冲区追加不超过请求量的字节。
     *
     * @brief 成功且未追加字节时正文结束。回调须及时返回，且不得抛出异常。
     */
    using body_source = functional::move_only_delegate<std::error_code(core::text::string &, std::size_t)>;

    /**
     * \lang english
     * @brief Consumes one span of bytes.
     *
     * @brief The view is valid only during the call. The callback must return promptly and must not throw.
     *
     * \lang simp-chinese
     * @brief 消费一段字节。
     *
     * @brief 字节视图仅在本次调用期间有效。回调须及时返回，且不得抛出异常。
     */
    using body_sink = functional::move_only_delegate<std::error_code(core::text::string_view)>;

    namespace implements {
        struct body_stream;
        struct body_access;
    }
}
#endif
