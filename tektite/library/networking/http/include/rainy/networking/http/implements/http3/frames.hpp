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
#ifndef RAINY_NETWORKING_HTTP3_FRAMES_HPP
#define RAINY_NETWORKING_HTTP3_FRAMES_HPP

#include <rainy/networking/http/implements/http3/stream.hpp>

namespace rainy::networking::http::http3 {
    core::collections::vector<nghttp3_nv> native_fields(header_fields &fields);
    bool encode_request(const request &message, header_fields &fields);
    bool decode_request(stream &value);
    bool encode_response(const response &message, header_fields &fields, bool preserve_length);
    bool decode_response(stream &value);
    bool permits_body(core::text::string_view method, http_code status) noexcept;
}
#endif
