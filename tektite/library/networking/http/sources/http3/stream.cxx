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
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/networking/http/implements/http3/stream.hpp>

namespace rainy::networking::http::http3 {
    nghttp3_ssize stream::pull(nghttp3_vec *vec, std::size_t count, std::uint32_t *flags) {
        if (!count || output_error) {
            return NGHTTP3_ERR_WOULDBLOCK;
        }
        auto block = core::memory::make_shared<send_block>();
        if (output) {
            output_error = implements::pull_body(output, block->bytes, implements::body_block_size);
            if (!output_error && output_limit && block->bytes.size() > output_limit - written) {
                output_error = std::make_error_code(std::errc::message_size);
            }
        } else if (buffered_offset < buffered_output.size()) {
            const auto length = (core::algorithm::min) (implements::body_block_size, buffered_output.size() - buffered_offset);
            block->bytes = buffered_output.substr(buffered_offset, length);
            buffered_offset += length;
        }
        if (output_error) {
            return NGHTTP3_ERR_WOULDBLOCK;
        }
        if (block->bytes.empty()) {
            *flags |= NGHTTP3_DATA_FLAG_EOF;
            output = nullptr;
            output_finished = true;
            return 0;
        }
        written += block->bytes.size();
        vec[0] = {reinterpret_cast<std::uint8_t *>(block->bytes.data()), block->bytes.size()};
        unacknowledged.push_back(utility::move(block));
        if (!output && buffered_offset == buffered_output.size()) {
            *flags |= NGHTTP3_DATA_FLAG_EOF;
            output_finished = true;
        }
        return 1;
    }

    void stream::acknowledge(std::uint64_t count) {
        while (count && !unacknowledged.empty()) {
            auto &block = *unacknowledged.front();
            const auto available = block.bytes.size() - block.acknowledged;
            if (count < available) {
                block.acknowledged += static_cast<std::size_t>(count);
                break;
            }
            count -= available;
            unacknowledged.erase(unacknowledged.begin());
        }
    }
}
