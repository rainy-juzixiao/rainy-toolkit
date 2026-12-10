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
#ifndef RAINY_NETWORKING_WEBSOCKET_FRAME_HPP
#define RAINY_NETWORKING_WEBSOCKET_FRAME_HPP
#include <cstdint>
#include <rainy/core/text/string.hpp>

namespace rainy::networking::websocket {
    /**
     * \lang english
     * @brief Identifies the contents of a complete WebSocket message.
     *
     * \lang simp-chinese
     * @brief 标识完整 WebSocket 消息的内容类型。
     */
    enum class message_type { text, binary };

    /**
     * \lang english
     * @brief Identifies the reason a WebSocket connection was closed.
     *
     * \lang simp-chinese
     * @brief 标识 WebSocket 连接关闭的原因。
     */
    enum class close_code : std::uint16_t {
        normal = 1000,
        going_away = 1001,
        protocol_error = 1002,
        unsupported_data = 1003,
        no_status = 1005,
        abnormal = 1006,
        invalid_payload = 1007,
        policy_violation = 1008,
        message_too_big = 1009,
        mandatory_extension = 1010,
        internal_error = 1011,
        service_restart = 1012,
        try_again_later = 1013
    };

    /**
     * \lang english
     * @brief Owns the contents of one text or binary message.
     *
     * @brief Text data is UTF-8. Binary data may contain arbitrary bytes.
     *
     * \lang simp-chinese
     * @brief 拥有一条文本或二进制消息的数据。
     *
     * @brief 文本数据使用 UTF-8，二进制数据可以包含任意字节。
     */
    struct message {
        message_type type{message_type::text};
        core::text::string data;
    };
}
#endif
