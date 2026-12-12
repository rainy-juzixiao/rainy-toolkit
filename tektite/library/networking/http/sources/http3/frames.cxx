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
#include <rainy/networking/http/implements/http2/stream.hpp>
#include <rainy/networking/http/implements/http3/frames.hpp>

namespace rainy::networking::http::http3 {
    core::collections::vector<nghttp3_nv> native_fields(header_fields &fields) {
        core::collections::vector<nghttp3_nv> result;
        result.reserve(fields.size());
        for (auto &[name, value]: fields) {
            result.push_back({reinterpret_cast<std::uint8_t *>(name.data()), reinterpret_cast<std::uint8_t *>(value.data()),
                              name.size(), value.size(), NGHTTP3_NV_FLAG_NONE});
        }
        return result;
    }

    bool encode_request(const request &message, header_fields &fields) {
        return http2::encode_request_fields(message, fields);
    }

    bool decode_request(stream &value) {
        core::text::string protocol;
        if (!http2::decode_request_fields(value.fields, value.incoming_request, &protocol)) {
            return false;
        }
        value.extended_connect = !protocol.empty();
        value.incoming_request.version(http_version::http_3);
        value.method = value.incoming_request.method();
        return true;
    }

    bool encode_response(const response &message, header_fields &fields, bool preserve_length) {
        return http2::encode_response_fields(message, fields, preserve_length);
    }

    bool decode_response(stream &value) {
        if (!http2::decode_response_fields(value.fields, value.incoming_response)) {
            return false;
        }
        value.incoming_response.version(http_version::http_3);
        return true;
    }

    bool permits_body(core::text::string_view method, http_code status) noexcept {
        return method != "HEAD" && status != http_code::no_content && status != http_code::not_modified &&
               status != http_code::reset_content && static_cast<unsigned>(status) >= 200;
    }
}
