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
#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/foundation/io/buffer.hpp>

namespace rainy::networking::http::http1 {
    std::size_t write_wire(http1::tcp_stream &stream, const core::text::string &wire, std::error_code &error) {
        const auto written = foundation::io::write(stream, foundation::io::const_buffer{wire.data(), wire.size()}, error);
        if (!error && written != wire.size()) {
            error = std::make_error_code(std::errc::io_error);
        }
        return written;
    }

    std::size_t write_wire(http1::tls_stream &stream, const core::text::string &wire, std::error_code &error) {
        const auto written = foundation::io::write(stream, foundation::io::const_buffer{wire.data(), wire.size()}, error);
        if (!error && written != wire.size()) {
            error = std::make_error_code(std::errc::io_error);
        }
        return written;
    }
    std::size_t write_request(tcp_stream &stream, const request &message, std::error_code &error) {
        const auto wire = encode_request(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }

    std::size_t write_request(tls_stream &stream, const request &message, std::error_code &error) {
        const auto wire = encode_request(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }

    std::size_t write_response(tcp_stream &stream, const response &message, std::error_code &error) {
        const auto wire = encode_response(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }

    std::size_t write_response(tls_stream &stream, const response &message, std::error_code &error) {
        const auto wire = encode_response(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }
}
