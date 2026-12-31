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
#ifndef RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_HANDSHAKE_HPP
#define RAINY_NETWORKING_WEBSOCKET_IMPLEMENTS_HANDSHAKE_HPP
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/stream_channel.hpp>
#include <rainy/networking/websocket/options.hpp>

namespace rainy::networking::websocket::implements {
    using subprotocols = core::collections::vector<core::text::string>;

    RAINY_TOOLKIT_API core::text::string accept_key(core::text::string_view key);
    bool valid_protocols(const subprotocols &protocols) noexcept;
    std::error_code configure_server_tls(foundation::io::net::ssl::context &context, const server_tls_options &options,
                                         transport_policy transport);
    rain_fn connect_and_upgrade(http::http1::connection &wire, const client_options &options, core::text::string_view url,
                                core::text::string &selected, std::uint16_t &status, bool &compressed) -> std::error_code;
    std::error_code connect_h2_tls(http::http1::connection &wire, const client_options &options,
                                     core::text::string_view url, http::request_target &target, bool &fallback,
                                     foundation::io::net::implements::deadline limit);
    bool build_h2_request(const client_options &options, const http::request_target &target, http::header_fields &fields);
    rain_fn validate_h2_response(const http::header_fields &fields, const subprotocols &protocols, core::text::string &selected,
                                 bool offered_permessage_deflate, bool &compressed) -> bool;
    rain_fn accept_h2_upgrade(http::http2::stream_channel &channel, const subprotocols &protocols, core::text::string &selected,
                              bool enable_permessage_deflate = false, bool *compressed = nullptr) -> bool;
    RAINY_TOOLKIT_API rain_fn accept_upgrade(http::http1::connection &wire, const subprotocols &protocols, http::request &request,
                                             core::text::string &selected, bool enable_permessage_deflate = false,
                                             bool *compressed = nullptr) -> std::error_code;
}
#endif
