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
#include <rainy/networking/websocket/implements/base64.hpp>

namespace rainy::networking::websocket::implements {
    namespace {
        constexpr core::text::string_view alphabet{"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"};
    }

    core::text::string base64(core::text::string_view bytes) {
        core::text::string encoded;
        for (std::size_t i = 0; i < bytes.size();) {
            const auto remaining = bytes.size() - i;
            const auto first = static_cast<unsigned char>(bytes[i++]);
            const auto second = remaining > 1 ? static_cast<unsigned char>(bytes[i++]) : 0;
            const auto third = remaining > 2 ? static_cast<unsigned char>(bytes[i++]) : 0;
            encoded += alphabet[first >> 2];
            encoded += alphabet[((first & 3) << 4) | (second >> 4)];
            encoded += remaining > 1 ? alphabet[((second & 15) << 2) | (third >> 6)] : '=';
            encoded += remaining > 2 ? alphabet[third & 63] : '=';
        }
        return encoded;
    }

    bool valid_key(core::text::string_view encoded) noexcept {
        if (encoded.size() != 24 || encoded.substr(22) != "==") {
            return false;
        }
        for (std::size_t i = 0; i < 22; ++i) {
            const auto index = alphabet.find(encoded[i]);
            if (index == core::text::string_view::npos || (i == 21 && (index & 15) != 0)) {
                return false;
            }
        }
        return true;
    }
}
