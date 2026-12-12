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
#ifndef RAINY_NETWORKING_HTTP_IMPLEMENTS_PROXY_HPP
#define RAINY_NETWORKING_HTTP_IMPLEMENTS_PROXY_HPP

#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/proxy.hpp>

namespace rainy::networking::http::implements {
    struct proxy_target {
        proxy_kind kind;
        core::text::string host;
        std::uint16_t port;
        core::text::string username;
        core::text::string password;
        bool tunnel;

        bool has_credentials() const noexcept {
            return !username.empty() || !password.empty();
        }
    };

    core::text::string proxy_authorization(const proxy_target &proxy);
    std::error_code connect_proxy(foundation::io::net::implements::deadline_stream &wire, const proxy_target &proxy,
                                  core::text::string_view target_host, std::uint16_t target_port, bool tunnel);
}
#endif
