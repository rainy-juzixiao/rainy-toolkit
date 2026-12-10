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
#include <rainy/networking/http/implements/http2/stream_channel.hpp>

namespace rainy::networking::http::http2 {
    stream_channel::stream_channel(connection &owner, core::memory::shared_ptr<stream> value) noexcept :
        owner_(owner), value_(utility::move(value)) {
    }

    core::text::string_view stream_channel::protocol() const noexcept {
        return value_->tunnel_protocol;
    }

    const header_fields &stream_channel::headers() const noexcept {
        return value_->method == "CONNECT" ? value_->incoming_response.headers() : value_->incoming_request.headers();
    }

    const request &stream_channel::upgrade_request() const noexcept {
        return value_->incoming_request;
    }
}
