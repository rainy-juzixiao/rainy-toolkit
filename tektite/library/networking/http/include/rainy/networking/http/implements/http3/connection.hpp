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
#ifndef RAINY_NETWORKING_HTTP3_CONNECTION_HPP
#define RAINY_NETWORKING_HTTP3_CONNECTION_HPP

#include <ngtcp2/ngtcp2_crypto.h>
#include <rainy/networking/http/implements/http3/quic_transport.hpp>
#include <rainy/networking/http/implements/http3/stream.hpp>

namespace rainy::networking::http::http3 {
    using packet_reader = functional::move_only_delegate<std::error_code(core::text::string &, implements::deadline)>;

    class connection {
    public:
        connection(udp_socket &socket, const udp_address &local, const udp_address &peer, packet_reader reader);
        ~connection();
        connection(const connection &) = delete;
        connection &operator=(const connection &) = delete;

        std::error_code start_client(SSL_CTX *context, const client_tls_options &tls, const core::text::string &host,
                                     const client_options &options);
        std::error_code start_server(SSL_CTX *context, const server_options &options, const ngtcp2_pkt_hd &initial,
                                     const ngtcp2_cid &source_id);
        result send(const request &message, implements::select_body_sink *select, implements::deadline limit);
        std::error_code serve(const implements::request_dispatch &dispatch, const core::concurrency::atomic<bool> &stop,
                              const server_options &options);
        bool reusable() const noexcept {
            return !failure_ && !going_away_;
        }
        void close(std::uint64_t code = NGHTTP3_H3_NO_ERROR) noexcept;

    private:
        using io_lock = foundation::concurrency::unique_lock<foundation::concurrency::mutex>;

        static ngtcp2_callbacks quic_callbacks(bool client) noexcept;
        static nghttp3_callbacks http_callbacks() noexcept;
        static nghttp3_ssize read_output(nghttp3_conn *, std::int64_t id, nghttp3_vec *vec, std::size_t count, std::uint32_t *flags,
                                         void *data, void *);
        std::error_code start(SSL_CTX *context, const ngtcp2_pkt_hd *initial, const ngtcp2_cid &source_id,
                              std::chrono::milliseconds idle, std::chrono::milliseconds timeout);
        int start_http();
        std::error_code step(implements::deadline limit);
        std::error_code flush();
        std::error_code yield_step(implements::deadline limit, io_lock &lock);
        void begin_shutdown();
        rain_fn trace_timeout(const char *phase, const stream *item = nullptr) const noexcept -> void;
        std::error_code fail(int code);
        stream *find(std::int64_t id) noexcept;
        stream &add(std::int64_t id);
        void consume(std::int64_t id, std::size_t bytes);
        void reset(stream &value, std::error_code error, std::uint64_t code = NGHTTP3_H3_REQUEST_CANCELLED);
        std::error_code next_body(stream &value, core::text::string &bytes, std::size_t maximum, io_lock *lock = nullptr);
        std::error_code reply(stream &value, const implements::request_dispatch &dispatch, const server_options &options);

        foundation::concurrency::mutex mutex_;
        const core::concurrency::atomic<bool> *stop_{};
        implements::deadline shutdown_ = (implements::deadline::max) ();
        std::chrono::milliseconds shutdown_timeout_{};
        udp_socket &socket_;
        const udp_address local_;
        const udp_address peer_;
        packet_reader read_;
        ngtcp2_crypto_conn_ref tls_ref_{};
        SSL *ssl_{};
        ngtcp2_crypto_ossl_ctx *crypto_{};
        ngtcp2_conn *quic_{};
        nghttp3_conn *http_{};
        core::collections::vector<core::memory::shared_ptr<stream>> streams_;
        std::error_code failure_;
        std::chrono::milliseconds request_timeout_{};
        std::size_t header_limit_{65536};
        std::size_t body_limit_{};
        ngtcp2_cid source_id_{};
        core::text::string verify_name_;
        bool client_{};
        bool going_away_{};
        bool close_sent_{};
        std::uint64_t close_code_{NGHTTP3_H3_GENERAL_PROTOCOL_ERROR};

        const bool diagnostics_ = diagnostics_enabled();
        std::size_t send_batches_{};
        std::size_t peak_batch_packets_{};
        std::size_t peak_batch_bytes_{};
        std::size_t last_send_quantum_{};
        std::size_t expiry_events_{};
    };

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(const client_options &options, std::error_code &error);
    core::memory::nebula_ptr<implements::server_backend> make_server_backend(const server_options &options, std::error_code &error);
}
#endif
