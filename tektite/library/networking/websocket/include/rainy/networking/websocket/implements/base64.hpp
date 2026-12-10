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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_BASE64_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_BASE64_HPP
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>

namespace rainy::networking::websocket::implements {
    RAINY_TOOLKIT_API core::text::string base64(core::text::string_view bytes);
    RAINY_TOOLKIT_API bool valid_key(core::text::string_view encoded) noexcept;
}
#endif
