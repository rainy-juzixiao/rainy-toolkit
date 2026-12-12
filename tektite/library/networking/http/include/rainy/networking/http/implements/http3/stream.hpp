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
#ifndef RAINY_NETWORKING_HTTP3_STREAM_HPP
#define RAINY_NETWORKING_HTTP3_STREAM_HPP

#include <nghttp3/nghttp3.h>
#include <rainy/networking/http/implements/backend.hpp>
#include <rainy/networking/http/implements/body.hpp>

namespace rainy::networking::http::http3 {
    struct send_block {
        core::text::string bytes;
        std::size_t acknowledged{};
    };

    struct stream {
        explicit stream(std::int64_t stream_id) : id(stream_id) {
        }

        std::int64_t id;
        implements::deadline limit{};
        request incoming_request;
        response incoming_response;
        header_fields fields;
        core::text::string method;
        core::text::string received;
        core::text::string buffered_output;
        core::collections::vector<core::memory::shared_ptr<send_block>> unacknowledged;
        body_source output;
        std::size_t buffered_offset{};
        std::size_t read_bytes{};
        std::size_t written{};
        std::size_t header_bytes{};
        std::size_t output_limit{};
        std::error_code error;
        std::error_code output_error;
        bool final_headers{};
        bool input_end{};
        bool dispatched{};
        bool discard{};
        bool reset_sent{};
        bool output_finished{};
        bool closed{};
        bool rejected{};
        bool extended_connect{};
        bool oversized_header{};

        nghttp3_ssize pull(nghttp3_vec *vec, std::size_t count, std::uint32_t *flags);
        void acknowledge(std::uint64_t count);
    };
}
#endif
