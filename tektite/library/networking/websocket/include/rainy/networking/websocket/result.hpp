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
#ifndef RAINY_NETWORKING_WEBSOCKET_RESULT_HPP
#define RAINY_NETWORKING_WEBSOCKET_RESULT_HPP
#include <rainy/networking/http/result.hpp>

namespace rainy::networking::websocket {
    /**
     * \lang english
     * @brief Reports success or an error from a WebSocket operation.
     *
     * @brief A successful result indicates that the requested operation completed.
     *
     * \lang simp-chinese
     * @brief 报告 WebSocket 操作的成功或错误。
     *
     * @brief 成功表示请求的操作已完成。
     */
    using http::result;
}
#endif
