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
#include <rainy/networking/websocket/implements/utf8.hpp>
#include <cstdint>

namespace rainy::networking::websocket::implements {
    bool valid_utf8(core::text::string_view text) noexcept {
        for (std::size_t i = 0; i < text.size();) {
            const auto first = static_cast<unsigned char>(text[i++]);
            if (first < 0x80) {
                continue;
            }
            unsigned remaining;
            std::uint32_t value;
            std::uint32_t minimum;
            if (first >= 0xc2 && first <= 0xdf) {
                remaining = 1;
                value = first & 0x1f;
                minimum = 0x80;
            } else if (first >= 0xe0 && first <= 0xef) {
                remaining = 2;
                value = first & 0x0f;
                minimum = 0x800;
            } else if (first >= 0xf0 && first <= 0xf4) {
                remaining = 3;
                value = first & 0x07;
                minimum = 0x10000;
            } else {
                return false;
            }
            if (remaining > text.size() - i) {
                return false;
            }
            while (remaining-- != 0) {
                const auto next = static_cast<unsigned char>(text[i++]);
                if ((next & 0xc0) != 0x80) {
                    return false;
                }
                value = (value << 6) | (next & 0x3f);
            }
            if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
                return false;
            }
        }
        return true;
    }
}
