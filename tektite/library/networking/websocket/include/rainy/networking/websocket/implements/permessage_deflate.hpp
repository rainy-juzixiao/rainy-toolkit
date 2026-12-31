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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_PERMESSAGE_DEFLATE_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_PERMESSAGE_DEFLATE_HPP
#include <cstddef>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/message.hpp>
#include <rainy/networking/websocket/options.hpp>
#include <system_error>
#if RAINY_HAS_COMPRESSION
#include <rainy/networking/http/implements/compression.hpp>
#endif

namespace rainy::networking::websocket::implements {
    RAINY_TOOLKIT_API rain_fn permessage_deflate_response() -> core::text::string_view;
    RAINY_TOOLKIT_API rain_fn append_permessage_deflate_offer(const client_options &options, http::header_fields &fields) -> void;
    RAINY_TOOLKIT_API rain_fn server_accepts_permessage_deflate(const http::header_fields &fields, bool enabled) -> bool;
    RAINY_TOOLKIT_API rain_fn client_accepts_permessage_deflate(const http::header_fields &fields, bool offered, bool &accepted)
        -> bool;

#if RAINY_HAS_COMPRESSION
    class RAINY_TOOLKIT_API permessage_deflate_encoder {
    public:
        permessage_deflate_encoder() noexcept;

        permessage_deflate_encoder(const permessage_deflate_encoder &) = delete;

        rain_fn operator=(const permessage_deflate_encoder &)->permessage_deflate_encoder & = delete;

        rain_fn compress(core::text::string_view input, core::text::string &output) -> std::error_code;

        RAINY_NODISCARD rain_fn ready() const noexcept -> bool;

        RAINY_NODISCARD rain_fn error() const noexcept -> std::error_code;

    private:
        http::implements::deflate_stream stream_;
        std::error_code error_;
    };

    class RAINY_TOOLKIT_API permessage_deflate_decoder {
    public:
        permessage_deflate_decoder() noexcept;

        permessage_deflate_decoder(const permessage_deflate_decoder &) = delete;

        rain_fn operator=(const permessage_deflate_decoder &)->permessage_deflate_decoder & = delete;

        rain_fn decompress(core::text::string_view input, core::text::string &output, std::size_t limit) -> std::error_code;

        RAINY_NODISCARD rain_fn ready() const noexcept -> bool;

        RAINY_NODISCARD rain_fn error() const noexcept -> std::error_code;

    private:
        http::implements::inflate_stream stream_;
        std::error_code error_;
    };
#endif
}

#endif
