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
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/http3/quic_transport.hpp>

#include <cstdlib>
#include <openssl/rand.h>
#include <openssl/x509v3.h>
#if !RAINY_USING_WINDOWS
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace rainy::networking::http::http3 {
    namespace {
#if RAINY_USING_WINDOWS
        constexpr auto invalid_socket = INVALID_SOCKET;
        void close_socket(SOCKET value) {
            ::closesocket(value);
        }
#else
        constexpr auto invalid_socket = -1;
        void close_socket(int value) {
            ::close(value);
        }
#endif
        constexpr unsigned char alpn[]{2, 'h', '3'};

        int choose_alpn(SSL *, const unsigned char **out, unsigned char *length, const unsigned char *in, unsigned size, void *) {
            unsigned char *selected{};
            if (SSL_select_next_proto(&selected, length, alpn, sizeof(alpn), in, size) != OPENSSL_NPN_NEGOTIATED) {
                return SSL_TLSEXT_ERR_ALERT_FATAL;
            }
            *out = selected;
            return SSL_TLSEXT_ERR_OK;
        }

        bool set_identity(SSL_CTX *context, const core::text::string &cert, const core::text::string &key) {
            return SSL_CTX_use_certificate_chain_file(context, cert.c_str()) == 1 &&
                   SSL_CTX_use_PrivateKey_file(context, key.c_str(), SSL_FILETYPE_PEM) == 1 && SSL_CTX_check_private_key(context) == 1;
        }

        SSL_CTX *new_context() {
            auto *context = SSL_CTX_new(TLS_method());
            if (context && (SSL_CTX_set_min_proto_version(context, TLS1_3_VERSION) != 1 ||
                            SSL_CTX_set_max_proto_version(context, TLS1_3_VERSION) != 1)) {
                SSL_CTX_free(context);
                return nullptr;
            }
            if (context) {
                SSL_CTX_set_session_cache_mode(context, SSL_SESS_CACHE_OFF);
                SSL_CTX_set_num_tickets(context, 0);
            }
            return context;
        }
    }

    bool udp_address::operator==(const udp_address &right) const noexcept {
        if (storage.ss_family != right.storage.ss_family) {
            return false;
        }
        if (storage.ss_family == AF_INET) {
            const auto &a = *reinterpret_cast<const sockaddr_in *>(data());
            const auto &b = *reinterpret_cast<const sockaddr_in *>(right.data());
            return a.sin_port == b.sin_port && a.sin_addr.s_addr == b.sin_addr.s_addr;
        }
        const auto &a = *reinterpret_cast<const sockaddr_in6 *>(data());
        const auto &b = *reinterpret_cast<const sockaddr_in6 *>(right.data());
        return a.sin6_port == b.sin6_port && a.sin6_scope_id == b.sin6_scope_id &&
               core::text::string_view{reinterpret_cast<const char *>(&a.sin6_addr), 16} ==
                   core::text::string_view{reinterpret_cast<const char *>(&b.sin6_addr), 16};
    }

    udp_socket::~udp_socket() {
        close();
    }

    std::error_code udp_socket::open(const address &endpoint, udp_address &bound, udp_address *remote) {
        close();
#if RAINY_USING_WINDOWS
        static const auto startup = [] {
            WSADATA data{};
            return WSAStartup(MAKEWORD(2, 2), &data);
        }();
        if (startup) {
            return std::make_error_code(std::errc::network_down);
        }
#endif
        char service[6]{};
        core::text::to_chars(service, service + 5, endpoint.port);
        addrinfo hints{};
        hints.ai_socktype = SOCK_DGRAM;
        hints.ai_protocol = IPPROTO_UDP;
        hints.ai_flags = remote ? 0 : AI_PASSIVE;
        addrinfo *addresses{};
        if (::getaddrinfo(endpoint.host.empty() ? nullptr : endpoint.host.c_str(), service, &hints, &addresses)) {
            return std::make_error_code(std::errc::host_unreachable);
        }
        for (auto *entry = addresses; entry; entry = entry->ai_next) {
            if (entry->ai_addrlen > sizeof(bound.storage)) {
                continue;
            }
            socket_ = ::socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
            if (socket_ == invalid_socket) {
                continue;
            }
            const auto len = static_cast<decltype(bound.size)>(entry->ai_addrlen);
            const auto result = remote ? ::connect(socket_, entry->ai_addr, len) : ::bind(socket_, entry->ai_addr, len);
            bound.size = sizeof(bound.storage);
            if (result == 0 && ::getsockname(socket_, bound.data(), &bound.size) == 0) {
                connected_ = remote != nullptr;
                if (remote) {
                    remote->size = len;
                    std::memcpy(remote->data(), entry->ai_addr, len);
                }
                break;
            }
            close();
        }
        ::freeaddrinfo(addresses);
        return socket_ == invalid_socket ? std::make_error_code(std::errc::not_connected) : std::error_code{};
    }

    std::error_code udp_socket::read(core::text::string &packet, udp_address &sender, implements::deadline limit) {
        auto timeout = std::chrono::ceil<std::chrono::milliseconds>(limit - std::chrono::steady_clock::now()).count();
        const auto milliseconds = static_cast<int>(
            (core::algorithm::min) ((core::algorithm::max) (timeout, decltype(timeout){0}), decltype(timeout){60000}));
#if RAINY_USING_WINDOWS
        WSAPOLLFD event{socket_, POLLRDNORM, 0};
        const int ready = WSAPoll(&event, 1, milliseconds);
#else
        pollfd event{socket_, POLLIN, 0};
        const int ready = ::poll(&event, 1, milliseconds);
#endif
        packet.clear();
        if (ready == 0) {
            return {};
        }
        if (ready < 0) {
#if !RAINY_USING_WINDOWS
            if (errno == EINTR) {
                return {};
            }
#endif
            return std::make_error_code(std::errc::io_error);
        }
        char bytes[65536];
        sender.size = sizeof(sender.storage);
        const auto received = ::recvfrom(socket_, bytes, sizeof(bytes), 0, sender.data(), &sender.size);
        if (received < 0) {
#if RAINY_USING_WINDOWS
            // An ICMP reset for a closed peer must not stop a shared UDP listener.
            if (!connected_ && WSAGetLastError() == WSAECONNRESET) {
                return {};
            }
#endif
            return std::make_error_code(std::errc::not_connected);
        }
        packet.assign(bytes, static_cast<std::size_t>(received));
        return {};
    }

    std::error_code udp_socket::send(core::text::string_view packet, const udp_address &peer) {
        // Darwin rejects an explicit destination on a connected UDP socket.
        const auto size = static_cast<int>(packet.size());
        const auto written = connected_ ? ::send(socket_, packet.data(), size, 0)
                                        : ::sendto(socket_, packet.data(), size, 0, peer.data(), peer.size);
        if (written < 0 || static_cast<std::size_t>(written) != packet.size()) {
            return std::make_error_code(std::errc::not_connected);
        }
        return {};
    }

    void udp_socket::close() noexcept {
        if (socket_ != invalid_socket) {
            close_socket(socket_);
            socket_ = invalid_socket;
        }
    }

    address public_address(const udp_address &value) {
        char host[NI_MAXHOST]{};
        if (::getnameinfo(value.data(), value.size, host, sizeof(host), nullptr, 0, NI_NUMERICHOST)) {
            return {};
        }
        const auto port = value.storage.ss_family == AF_INET ? reinterpret_cast<const sockaddr_in *>(value.data())->sin_port
                                                             : reinterpret_cast<const sockaddr_in6 *>(value.data())->sin6_port;
        return {host, ntohs(port)};
    }

    std::error_code tls_error() noexcept {
        return foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
    }

    tls_context::~tls_context() {
        SSL_CTX_free(value);
    }

    std::error_code tls_context::client(const client_tls_options &options) {
        value = new_context();
        if (!value || SSL_CTX_set_alpn_protos(value, alpn, sizeof(alpn)) != 0) {
            return tls_error();
        }
        SSL_CTX_set_verify(value, options.verify_peer ? SSL_VERIFY_PEER : SSL_VERIFY_NONE, nullptr);
        if ((options.verify_peer &&
             (options.ca_file.empty() ? SSL_CTX_set_default_verify_paths(value)
                                      : SSL_CTX_load_verify_locations(value, options.ca_file.c_str(), nullptr)) != 1) ||
            ((!options.client_certificate_file.empty() || !options.client_private_key_file.empty()) &&
             !set_identity(value, options.client_certificate_file, options.client_private_key_file))) {
            return tls_error();
        }
        return {};
    }

    std::error_code tls_context::server(const server_tls_options &options) {
        value = new_context();
        if (!value || !set_identity(value, options.certificate_chain_file, options.private_key_file)) {
            return tls_error();
        }
        SSL_CTX_set_alpn_select_cb(value, choose_alpn, nullptr);
        if (options.require_client_certificate) {
            if (options.ca_file.empty() || SSL_CTX_load_verify_locations(value, options.ca_file.c_str(), nullptr) != 1) {
                return tls_error();
            }
            SSL_CTX_set_verify(value, SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
        }
        return {};
    }

    std::error_code configure_ssl(SSL *ssl, const client_tls_options &options, const core::text::string &host) {
        const auto &name = options.server_name.empty() ? host : options.server_name;
        unsigned char bytes[16];
        const bool ip = ::inet_pton(AF_INET, name.c_str(), bytes) == 1 || ::inet_pton(AF_INET6, name.c_str(), bytes) == 1;
        if ((!ip && SSL_set_tlsext_host_name(ssl, name.c_str()) != 1) ||
            (options.verify_hostname && (ip ? X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), name.c_str())
                                            : X509_VERIFY_PARAM_set1_host(SSL_get0_param(ssl), name.c_str(), 0)) != 1)) {
            return tls_error();
        }
        return {};
    }

    bool verify_ssl_name(SSL *ssl, const core::text::string &name) noexcept {
        const auto *certificate = SSL_get0_peer_certificate(ssl);
        if (!certificate) {
            return false;
        }
        unsigned char bytes[16];
        const bool ip = ::inet_pton(AF_INET, name.c_str(), bytes) == 1 || ::inet_pton(AF_INET6, name.c_str(), bytes) == 1;
        auto *peer = const_cast<X509 *>(certificate);
        return (ip ? X509_check_ip_asc(peer, name.c_str(), 0) : X509_check_host(peer, name.c_str(), name.size(), 0, nullptr)) == 1;
    }

    rain_fn diagnostics_enabled() noexcept -> bool {
        static const bool enabled = [] {
            const auto *value = std::getenv("RAINY_HTTP3_DIAGNOSTICS");
            return value && value[0] == '1' && value[1] == '\0';
        }();
        return enabled;
    }

    ngtcp2_tstamp timestamp() noexcept {
        return static_cast<ngtcp2_tstamp>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    ngtcp2_duration duration(std::chrono::milliseconds interval) noexcept {
        return interval.count() > 0 ? static_cast<ngtcp2_duration>(interval.count()) * NGTCP2_MILLISECONDS : 0;
    }

    bool random_bytes(std::uint8_t *bytes, std::size_t size) noexcept {
        return RAND_bytes(bytes, static_cast<int>(size)) == 1;
    }
}
