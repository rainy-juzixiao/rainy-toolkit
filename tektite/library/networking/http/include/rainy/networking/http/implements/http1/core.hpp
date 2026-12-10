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
#ifndef RAINY_NETWORKING_HTTP_IMPLEMENTS_HTTP1_HPP
#define RAINY_NETWORKING_HTTP_IMPLEMENTS_HTTP1_HPP
#include <rainy/networking/http/implements/http1/stream.hpp>

#include <system_error>

namespace rainy::networking::http::http1 {
    enum class response_framing {
        none,
        content_length,
        chunked,
        close_delimited,
        tunnel
    };

    class connection;

    class RAINY_TOOLKIT_API reader {
    public:
        core::text::string head(http1::tcp_stream &stream, std::error_code &error, bool exact = false);
        core::text::string head(http1::tls_stream &stream, std::error_code &error, bool exact = false);
        core::text::string line(http1::tcp_stream &stream, std::error_code &error);
        core::text::string line(http1::tls_stream &stream, std::error_code &error);
        core::text::string body(http1::tcp_stream &stream, std::size_t length, std::error_code &error);
        core::text::string body(http1::tls_stream &stream, std::size_t length, std::error_code &error);
        core::text::string chunked_body(http1::tcp_stream &stream, std::error_code &error);
        core::text::string chunked_body(http1::tls_stream &stream, std::error_code &error);
        core::text::string until_eof(http1::tcp_stream &stream, std::error_code &error);
        core::text::string until_eof(http1::tls_stream &stream, std::error_code &error);

        bool buffered() const noexcept { return !pending_.empty(); }
        core::text::string release_buffered() noexcept {
            core::text::string pending;
            pending.swap(pending_);
            return pending;
        }
        core::text::string head(connection &stream, std::error_code &error, std::size_t limit,
                                core::text::string_view prefix = {});
        core::text::string line(connection &stream, std::error_code &error);
        std::size_t read_some(connection &stream, core::text::string &out, std::size_t maximum, std::error_code &error);
        core::text::string body(connection &stream, std::size_t length, std::error_code &error);
        core::text::string chunked_body(connection &stream, std::error_code &error, std::size_t limit);
        core::text::string until_eof(connection &stream, std::error_code &error, std::size_t limit);

    private:
        core::text::string pending_;
    };

    RAINY_TOOLKIT_API bool parse_request_head(core::text::string_view head, request &message, std::size_t &length, bool &chunked,
                                              std::error_code &error);
    RAINY_TOOLKIT_API bool parse_response_head(core::text::string_view head, response &message, std::size_t &length,
                                               response_framing &framing, core::text::string_view request_method,
                                               std::error_code &error);
    RAINY_TOOLKIT_API bool parse_chunk_size(core::text::string_view line, std::size_t &length);
    RAINY_TOOLKIT_API core::text::string encode_request(const request &message, std::error_code &error);
    core::text::string encode_request_head(const request &message, std::error_code &error);
    core::text::string encode_response_head(const response &message, core::text::string_view method, std::error_code &error);
    RAINY_TOOLKIT_API core::text::string encode_response(const response &message, std::error_code &error);
    RAINY_TOOLKIT_API core::text::string encode_response(const response &message, core::text::string_view request_method,
                                                         std::error_code &error);
    RAINY_TOOLKIT_API std::size_t write_wire(http1::tcp_stream &stream, const core::text::string &wire, std::error_code &error);
    RAINY_TOOLKIT_API std::size_t write_wire(http1::tls_stream &stream, const core::text::string &wire, std::error_code &error);
}

namespace rainy::networking::http::implements {
    bool is_token(core::text::string_view value) noexcept;
    bool is_field_value(core::text::string_view value) noexcept;
    bool valid_trailer(core::text::string_view line);
    bool has_connection_option(const header_fields &headers, core::text::string_view option);
    void decoded_chunked_headers(header_fields &headers, std::size_t length);
    core::text::string decimal_string(std::size_t value);
    bool append_chunked_body(core::text::string &wire, core::text::string_view body);
}
#endif
