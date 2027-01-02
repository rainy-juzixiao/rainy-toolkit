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
#ifndef RAINY_NETWORKING_HTTP3_QUIC_TRANSPORT_HPP
#define RAINY_NETWORKING_HTTP3_QUIC_TRANSPORT_HPP

#include <rainy/core/platform.hpp>
#include <rainy/networking/http/implements/backend.hpp>

#if RAINY_USING_WINDOWS
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/socket.h>
#endif

#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>
#include <openssl/ssl.h>

namespace rainy::networking::http::http3 {
    struct udp_address {
        sockaddr_storage storage{};
#if RAINY_USING_WINDOWS
        int size{};
#else
        socklen_t size{};
#endif
        const sockaddr *data() const noexcept {
            return reinterpret_cast<const sockaddr *>(&storage);
        }
        sockaddr *data() noexcept {
            return reinterpret_cast<sockaddr *>(&storage);
        }
        bool operator==(const udp_address &right) const noexcept;
    };

    class udp_socket {
    public:
        udp_socket() = default;
        ~udp_socket();
        udp_socket(const udp_socket &) = delete;
        udp_socket &operator=(const udp_socket &) = delete;

        std::error_code open(const address &endpoint, udp_address &bound, udp_address *remote = nullptr);
        std::error_code read(core::text::string &packet, udp_address &sender, implements::deadline limit);
        std::error_code send(core::text::string_view packet, const udp_address &peer);
        void close() noexcept;

    private:
#if RAINY_USING_WINDOWS
        SOCKET socket_{INVALID_SOCKET};
#else
        int socket_{-1};
#endif
        bool connected_{};
    };

    struct tls_context {
        tls_context() = default;
        tls_context(const tls_context &) = delete;
        tls_context &operator=(const tls_context &) = delete;
        SSL_CTX *value{};
        ~tls_context();
        std::error_code client(const client_tls_options &options);
        std::error_code server(const server_tls_options &options);
    };

    std::error_code tls_error() noexcept;
    std::error_code configure_ssl(SSL *ssl, const client_tls_options &options, const core::text::string &host);
    bool verify_ssl_name(SSL *ssl, const core::text::string &name) noexcept;
    address public_address(const udp_address &value);
    rain_fn diagnostics_enabled() noexcept -> bool;
    ngtcp2_tstamp timestamp() noexcept;
    ngtcp2_duration duration(std::chrono::milliseconds interval) noexcept;
    bool random_bytes(std::uint8_t *bytes, std::size_t size) noexcept;
}
#endif
