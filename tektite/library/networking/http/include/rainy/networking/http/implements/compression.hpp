/*
 * Copyright 2027 rainy-juzixiao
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
#ifndef RAINY_NETWORKING_HTTP_IMPLEMENTS_COMPRESSION_HPP
#define RAINY_NETWORKING_HTTP_IMPLEMENTS_COMPRESSION_HPP

#include <cstddef>
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/body.hpp>
#include <rainy/networking/http/fields.hpp>
#include <system_error>

namespace rainy::networking::http {
    class request;
    class response;
    struct server_options;
}

namespace rainy::networking::http::implements {
#if RAINY_HAS_COMPRESSION
    inline constexpr int gzip_window_bits = 15 + 16;
    inline constexpr int raw_deflate_window_bits = -15;

    class RAINY_TOOLKIT_API deflate_stream {
    public:
        explicit deflate_stream(int window_bits = raw_deflate_window_bits) noexcept;
        ~deflate_stream();

        deflate_stream(const deflate_stream &) = delete;
        rain_fn operator=(const deflate_stream &)->deflate_stream & = delete;

        deflate_stream(deflate_stream &&right) noexcept;
        rain_fn operator=(deflate_stream &&right) noexcept -> deflate_stream &;

        rain_fn write(core::text::string_view input, body_sink &sink, bool sync) -> std::error_code;
        rain_fn finish(body_sink &sink) -> std::error_code;
        rain_fn reset() -> std::error_code;
        RAINY_NODISCARD rain_fn finished() const noexcept -> bool;
        RAINY_NODISCARD rain_fn ready() const noexcept -> bool;
        RAINY_NODISCARD rain_fn error() const noexcept -> std::error_code;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
        std::error_code error_;
    };

    class RAINY_TOOLKIT_API inflate_stream {
    public:
        explicit inflate_stream(int window_bits = raw_deflate_window_bits) noexcept;
        ~inflate_stream();

        inflate_stream(const inflate_stream &) = delete;
        rain_fn operator=(const inflate_stream &)->inflate_stream & = delete;

        inflate_stream(inflate_stream &&right) noexcept;
        rain_fn operator=(inflate_stream &&right) noexcept -> inflate_stream &;

        rain_fn write(core::text::string_view input, body_sink &sink, std::size_t limit, std::size_t &total) -> std::error_code;
        rain_fn finish(body_sink &sink, std::size_t limit, std::size_t &total) -> std::error_code;
        rain_fn reset() -> std::error_code;
        RAINY_NODISCARD rain_fn at_sync_point() noexcept -> bool;
        RAINY_NODISCARD rain_fn finished() const noexcept -> bool;
        RAINY_NODISCARD rain_fn ready() const noexcept -> bool;
        RAINY_NODISCARD rain_fn error() const noexcept -> std::error_code;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
        std::error_code error_;
    };

    struct content_coding_negotiation {
        bool gzip_acceptable{false};
        bool identity_acceptable{true};
        bool prefer_gzip{false};
    };

    RAINY_TOOLKIT_API rain_fn negotiate_content_coding(const header_fields &headers) -> content_coding_negotiation;
    RAINY_TOOLKIT_API rain_fn apply_server_compression(const server_options &options, const request &message, response &reply)
        -> std::error_code;
    RAINY_TOOLKIT_API rain_fn response_uses_single_gzip(const response &reply) -> bool;
    RAINY_TOOLKIT_API rain_fn remove_consumed_content_encoding(response &reply) -> void;
    RAINY_TOOLKIT_API rain_fn compress_gzip(core::text::string_view input, core::text::string &output) -> std::error_code;
    RAINY_TOOLKIT_API rain_fn make_gzip_source(body_source source, std::size_t max_input_size = 0) -> body_source;
#endif
}

#endif
