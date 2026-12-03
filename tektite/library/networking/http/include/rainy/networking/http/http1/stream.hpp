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
#ifndef RAINY_NETWORKING_HTTP_HTTP1_STREAM_HPP
#define RAINY_NETWORKING_HTTP_HTTP1_STREAM_HPP
#include <rainy/foundation/io/network/internet.hpp>
#include <rainy/foundation/io/network/ssl/stream.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/response.hpp>

#include <cstddef>
#include <system_error>

namespace rainy::networking::http::http1 {
    using tcp_stream = foundation::io::net::ip::tcp::socket;
    using tls_stream = foundation::io::net::ssl::stream<tcp_stream>;

    RAINY_TOOLKIT_API std::size_t write_request(tcp_stream &stream, const request &message, std::error_code &error);
    RAINY_TOOLKIT_API std::size_t write_request(tls_stream &stream, const request &message, std::error_code &error);
    RAINY_TOOLKIT_API std::size_t write_response(tcp_stream &stream, const response &message, std::error_code &error);
    RAINY_TOOLKIT_API std::size_t write_response(tls_stream &stream, const response &message, std::error_code &error);
}
#endif
