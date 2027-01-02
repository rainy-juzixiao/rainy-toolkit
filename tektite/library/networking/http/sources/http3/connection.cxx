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
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/http2/stream.hpp>
#include <rainy/networking/http/implements/http3/connection.hpp>
#include <rainy/networking/http/implements/http3/frames.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

#include <cstdio>
#include <limits>

namespace rainy::networking::http::http3 {
    namespace {
        using clock = std::chrono::steady_clock;
        using core::text::string;
        using core::text::string_view;
        constexpr std::size_t flight_window = 65536;
        constexpr std::size_t connection_window = 1024 * 1024;
        constexpr std::size_t stream_count = 32;
        constexpr std::size_t routing_prefix = 8;

        template <class Callback>
        int protect(Callback callback, int error) noexcept {
            try {
                return callback();
            } catch (...) {
                return error;
            }
        }

        std::error_code error(std::errc code) {
            return std::make_error_code(code);
        }

        ngtcp2_path path_for(const udp_address &local, const udp_address &peer) {
            return {{const_cast<sockaddr *>(local.data()), static_cast<ngtcp2_socklen>(local.size)},
                    {const_cast<sockaddr *>(peer.data()), static_cast<ngtcp2_socklen>(peer.size)},
                    nullptr};
        }

        bool length_valid(stream &item, const header_fields &fields, bool expected_body) {
            return http2::valid_content_length(fields, item.read_bytes, expected_body);
        }
    }

    connection::connection(udp_socket &socket, const udp_address &local, const udp_address &peer, packet_reader reader) :
        socket_(socket), local_(local), peer_(peer), read_(utility::move(reader)) {
    }

    connection::~connection() {
        if (quic_) {
            ngtcp2_conn_del(quic_);
        }
        if (http_) {
            nghttp3_conn_del(http_);
        }
        if (ssl_) {
            SSL_set_app_data(ssl_, nullptr);
            SSL_free(ssl_);
        }
        if (crypto_) {
            ngtcp2_crypto_ossl_ctx_del(crypto_);
        }
    }

    std::error_code connection::start_client(SSL_CTX *context, const client_tls_options &tls, const string &host,
                                             const client_options &options) {
        client_ = true;
        request_timeout_ = options.timeout;
        body_limit_ = options.max_response_body_size ? options.max_response_body_size : (std::numeric_limits<std::size_t>::max)();
        ngtcp2_cid source{};
        source.datalen = 16;
        if (!random_bytes(source.data, source.datalen)) {
            return tls_error();
        }
        if (const auto status = start(context, nullptr, source, std::chrono::seconds{60}, options.timeout)) {
            return status;
        }
        if (tls.verify_hostname && !tls.verify_peer) {
            verify_name_ = tls.server_name.empty() ? host : tls.server_name;
        }
        return configure_ssl(ssl_, tls, host);
    }

    std::error_code connection::start_server(SSL_CTX *context, const server_options &options, const ngtcp2_pkt_hd &initial,
                                             const ngtcp2_cid &source_id) {
        header_limit_ = options.max_request_header_size;
        body_limit_ = options.max_request_body_size;
        request_timeout_ = options.request_timeout;
        return start(context, &initial, source_id, options.idle_timeout, options.request_timeout);
    }

    std::error_code connection::start(SSL_CTX *context, const ngtcp2_pkt_hd *initial, const ngtcp2_cid &source_id,
                                      std::chrono::milliseconds idle, std::chrono::milliseconds timeout) {
        static const auto initialized = ngtcp2_crypto_ossl_init() == 0;
        ssl_ = SSL_new(context);
        if (!initialized || !ssl_ || ngtcp2_crypto_ossl_ctx_new(&crypto_, ssl_) != 0) {
            return tls_error();
        }
        tls_ref_ = {[](ngtcp2_crypto_conn_ref *ref) { return static_cast<connection *>(ref->user_data)->quic_; }, this};
        SSL_set_app_data(ssl_, &tls_ref_);
        if (client_) {
            SSL_set_connect_state(ssl_);
        } else {
            SSL_set_accept_state(ssl_);
        }
        const auto configured =
            client_ ? ngtcp2_crypto_ossl_configure_client_session(ssl_) : ngtcp2_crypto_ossl_configure_server_session(ssl_);
        if (configured != 0) {
            return tls_error();
        }
        source_id_ = source_id;
        ngtcp2_settings settings{};
        ngtcp2_settings_default(&settings);
        settings.initial_ts = timestamp();
        if (timeout.count() > 0) {
            settings.handshake_timeout = duration(timeout);
        }
        ngtcp2_transport_params params{};
        ngtcp2_transport_params_default(&params);
        params.initial_max_data = connection_window;
        params.initial_max_stream_data_bidi_local = flight_window;
        params.initial_max_stream_data_bidi_remote = flight_window;
        params.initial_max_stream_data_uni = flight_window;
        params.initial_max_streams_bidi = client_ ? 0 : stream_count;
        params.initial_max_streams_uni = 3;
        params.max_idle_timeout = duration(idle);
        params.disable_active_migration = 1;
        ngtcp2_cid destination{};
        if (client_) {
            destination.datalen = 16;
            if (!random_bytes(destination.data, destination.datalen)) {
                return tls_error();
            }
        } else {
            destination = initial->scid;
            params.original_dcid = initial->dcid;
            params.original_dcid_present = 1;
        }
        const auto callbacks = quic_callbacks(client_);
        const auto path = path_for(local_, peer_);
        const int status = client_ ? ngtcp2_conn_client_new(&quic_, &destination, &source_id_, &path, NGTCP2_PROTO_VER_V1, &callbacks,
                                                            &settings, &params, nullptr, this)
                                   : ngtcp2_conn_server_new(&quic_, &destination, &source_id_, &path, initial->version, &callbacks,
                                                            &settings, &params, nullptr, this);
        if (status) {
            return fail(status);
        }
        ngtcp2_conn_set_tls_native_handle(quic_, crypto_);
        return {};
    }

    ngtcp2_callbacks connection::quic_callbacks(bool client) noexcept {
        ngtcp2_callbacks out{};
        out.client_initial = client ? ngtcp2_crypto_client_initial_cb : nullptr;
        out.recv_client_initial = client ? nullptr : ngtcp2_crypto_recv_client_initial_cb;
        out.recv_crypto_data = ngtcp2_crypto_recv_crypto_data_cb;
        out.encrypt = ngtcp2_crypto_encrypt_cb;
        out.decrypt = ngtcp2_crypto_decrypt_cb;
        out.hp_mask = ngtcp2_crypto_hp_mask_cb;
        out.recv_retry = client ? ngtcp2_crypto_recv_retry_cb : nullptr;
        out.update_key = ngtcp2_crypto_update_key_cb;
        out.delete_crypto_aead_ctx = ngtcp2_crypto_delete_crypto_aead_ctx_cb;
        out.delete_crypto_cipher_ctx = ngtcp2_crypto_delete_crypto_cipher_ctx_cb;
        out.get_path_challenge_data = ngtcp2_crypto_get_path_challenge_data_cb;
        out.version_negotiation = ngtcp2_crypto_version_negotiation_cb;
        out.rand = [](std::uint8_t *dest, std::size_t len, const ngtcp2_rand_ctx *) {
            if (!random_bytes(dest, len)) {
                std::memset(dest, 0, len);
            }
        };
        out.get_new_connection_id = [](ngtcp2_conn *, ngtcp2_cid *cid, std::uint8_t *token, std::size_t length, void *data) {
            auto &self = *static_cast<connection *>(data);
            if (!random_bytes(cid->data, length) || !random_bytes(token, NGTCP2_STATELESS_RESET_TOKENLEN)) {
                return NGTCP2_ERR_CALLBACK_FAILURE;
            }
            if (!self.client_ && length >= routing_prefix) {
                std::memcpy(cid->data, self.source_id_.data, routing_prefix);
            }
            cid->datalen = length;
            return 0;
        };
        const ngtcp2_recv_key setup = [](ngtcp2_conn *, ngtcp2_encryption_level level, void *data) {
            return level == NGTCP2_ENCRYPTION_LEVEL_1RTT
                       ? protect([&] { return static_cast<connection *>(data)->start_http(); }, NGTCP2_ERR_CALLBACK_FAILURE)
                       : 0;
        };
        if (client) {
            out.recv_rx_key = setup;
        } else {
            out.recv_tx_key = setup;
        }
        out.recv_stream_data = [](ngtcp2_conn *, std::uint32_t flags, std::int64_t id, std::uint64_t, const std::uint8_t *bytes,
                                  std::size_t length, void *data, void *) {
            auto &self = *static_cast<connection *>(data);
            if (!self.http_) {
                return NGTCP2_ERR_CALLBACK_FAILURE;
            }
            const auto read = nghttp3_conn_read_stream(self.http_, id, bytes, length, (flags & NGTCP2_STREAM_DATA_FLAG_FIN) != 0);
            if (read < 0) {
                self.close_code_ = nghttp3_err_infer_quic_app_error_code(static_cast<int>(read));
                return NGTCP2_ERR_CALLBACK_FAILURE;
            }
            self.consume(id, static_cast<std::size_t>(read));
            return 0;
        };
        out.acked_stream_data_offset = [](ngtcp2_conn *, std::int64_t id, std::uint64_t, std::uint64_t length, void *data, void *) {
            const auto &self = *static_cast<connection *>(data);
            return self.http_ && nghttp3_conn_add_ack_offset(self.http_, id, length) ? NGTCP2_ERR_CALLBACK_FAILURE : 0;
        };
        out.extend_max_stream_data = [](ngtcp2_conn *, std::int64_t id, std::uint64_t, void *data, void *) {
            const auto &self = *static_cast<connection *>(data);
            if (self.http_) {
                nghttp3_conn_unblock_stream(self.http_, id);
            }
            return 0;
        };
        out.extend_max_remote_streams_bidi = [](ngtcp2_conn *, std::uint64_t limit, void *data) {
            const auto &self = *static_cast<connection *>(data);
            if (self.http_ && !self.client_) {
                nghttp3_conn_set_max_client_streams_bidi(self.http_, limit);
            }
            return 0;
        };
        out.stream_close = [](ngtcp2_conn *quic, std::uint32_t flags, std::int64_t id, std::uint64_t code, void *data, void *) {
            auto &self = *static_cast<connection *>(data);
            const auto app_error = (flags & NGTCP2_STREAM_CLOSE_FLAG_APP_ERROR_CODE_SET) ? code : NGHTTP3_H3_NO_ERROR;
            if (auto *item = self.find(id)) {
                item->closed = true;
                if (app_error != NGHTTP3_H3_NO_ERROR && !item->error) {
                    item->error = error(std::errc::connection_reset);
                }
            }
            if (self.http_) {
                const auto status = nghttp3_conn_close_stream(self.http_, id, app_error);
                if (status && status != NGHTTP3_ERR_STREAM_NOT_FOUND) {
                    return NGTCP2_ERR_CALLBACK_FAILURE;
                }
            }
            if (!self.client_ && ngtcp2_is_bidi_stream(id)) {
                ngtcp2_conn_extend_max_streams_bidi(quic, 1);
            }
            return 0;
        };
        out.stream_reset = [](ngtcp2_conn *, std::int64_t id, std::uint64_t, std::uint64_t, void *data, void *) {
            auto &self = *static_cast<connection *>(data);
            if (auto *item = self.find(id); item && !item->error && !item->input_end) {
                item->error = error(std::errc::connection_reset);
            }
            if (self.http_) {
                nghttp3_conn_shutdown_stream_read(self.http_, id);
            }
            return 0;
        };
        out.recv_stop_sending = [](ngtcp2_conn *, std::int64_t id, std::uint64_t, void *data, void *) {
            auto &self = *static_cast<connection *>(data);
            if (self.http_) {
                nghttp3_conn_shutdown_stream_write(self.http_, id);
            }
            return 0;
        };
        return out;
    }

    int connection::start_http() {
        if (http_) {
            return 0;
        }
        auto callbacks = http_callbacks();
        nghttp3_settings settings{};
        nghttp3_settings_default(&settings);
        settings.enable_connect_protocol = !client_;
        settings.qpack_max_dtable_capacity = 4096;
        settings.qpack_blocked_streams = 8;
        const auto made = client_ ? nghttp3_conn_client_new(&http_, &callbacks, &settings, nullptr, this)
                                  : nghttp3_conn_server_new(&http_, &callbacks, &settings, nullptr, this);
        if (made) {
            return NGTCP2_ERR_CALLBACK_FAILURE;
        }
        if (!client_) {
            nghttp3_conn_set_max_client_streams_bidi(http_, stream_count);
        }
        std::int64_t control, encoder, decoder;
        if (ngtcp2_conn_open_uni_stream(quic_, &control, nullptr) || ngtcp2_conn_open_uni_stream(quic_, &encoder, nullptr) ||
            ngtcp2_conn_open_uni_stream(quic_, &decoder, nullptr) || nghttp3_conn_bind_control_stream(http_, control) ||
            nghttp3_conn_bind_qpack_streams(http_, encoder, decoder)) {
            return NGTCP2_ERR_CALLBACK_FAILURE;
        }
        return 0;
    }

    stream *connection::find(std::int64_t id) noexcept {
        for (const auto &item: streams_) {
            if (item->id == id) {
                return item.get();
            }
        }
        return nullptr;
    }

    stream &connection::add(std::int64_t id) {
        auto item = core::memory::make_shared<stream>(id);
        item->limit = foundation::io::net::implements::after(request_timeout_);
        auto &result = *item;
        streams_.push_back(utility::move(item));
        return result;
    }

    void connection::consume(std::int64_t id, std::size_t bytes) {
        if (bytes) {
            ngtcp2_conn_extend_max_stream_offset(quic_, id, bytes);
            ngtcp2_conn_extend_max_offset(quic_, bytes);
        }
    }

    nghttp3_callbacks connection::http_callbacks() noexcept {
        nghttp3_callbacks out{};
        out.begin_headers = [](nghttp3_conn *, std::int64_t id, void *data, void *) {
            return protect(
                [&] {
                    auto &self = *static_cast<connection *>(data);
                    auto *item = self.find(id);
                    if (!item && self.client_) {
                        return NGHTTP3_ERR_CALLBACK_FAILURE;
                    }
                    if (!item) {
                        item = &self.add(id);
                    }
                    item->fields.clear();
                    item->header_bytes = 0;
                    item->oversized_header = false;
                    return 0;
                },
                NGHTTP3_ERR_CALLBACK_FAILURE);
        };
        out.recv_header = [](nghttp3_conn *, std::int64_t id, std::int32_t, nghttp3_rcbuf *name, nghttp3_rcbuf *value, std::uint8_t,
                             void *data, void *) {
            return protect(
                [&] {
                    auto &self = *static_cast<connection *>(data);
                    auto &item = *self.find(id);
                    const auto n = nghttp3_rcbuf_get_buf(name);
                    const auto v = nghttp3_rcbuf_get_buf(value);
                    const auto remaining = self.header_limit_ - item.header_bytes;
                    if (remaining < 32 || n.len > remaining - 32 || v.len > remaining - 32 - n.len) {
                        item.oversized_header = true;
                    } else if (!item.oversized_header) {
                        item.fields.push_back({string{reinterpret_cast<const char *>(n.base), n.len},
                                               string{reinterpret_cast<const char *>(v.base), v.len}});
                        item.header_bytes += 32 + n.len + v.len;
                    }
                    return 0;
                },
                NGHTTP3_ERR_CALLBACK_FAILURE);
        };
        out.end_headers = [](nghttp3_conn *, std::int64_t id, int, void *data, void *) {
            return protect(
                [&] {
                    auto &self = *static_cast<connection *>(data);
                    auto &item = *self.find(id);
                    if (self.client_) {
                        if (item.oversized_header) {
                            item.error = error(std::errc::message_size);
                        } else if (!decode_response(item)) {
                            item.error = error(std::errc::protocol_error);
                        } else if (item.incoming_response.status() == http_code::switching_protocols) {
                            item.error = error(std::errc::operation_not_supported);
                        } else if (static_cast<unsigned>(item.incoming_response.status()) >= 200) {
                            item.final_headers = true;
                        }
                    } else {
                        item.final_headers = true;
                        item.rejected = item.oversized_header || !decode_request(item);
                    }
                    return 0;
                },
                NGHTTP3_ERR_CALLBACK_FAILURE);
        };
        out.end_stream = [](nghttp3_conn *, std::int64_t id, void *data, void *) {
            auto &self = *static_cast<connection *>(data);
            if (auto *item = self.find(id)) {
                item->input_end = true;
                if (self.client_ && !item->error &&
                    (!item->final_headers || !length_valid(*item, item->incoming_response.headers(),
                                                           permits_body(item->method, item->incoming_response.status())))) {
                    item->error = error(std::errc::protocol_error);
                }
            }
            return 0;
        };
        out.recv_data = [](nghttp3_conn *, std::int64_t id, const std::uint8_t *bytes, std::size_t count, void *data, void *) {
            return protect(
                [&] {
                    auto &self = *static_cast<connection *>(data);
                    auto &item = *self.find(id);
                    if (!item.error && count > self.body_limit_ - item.read_bytes) {
                        item.error = error(std::errc::message_size);
                    }
                    if (!item.error) {
                        item.read_bytes += count;
                    }
                    if (item.error || item.discard) {
                        self.consume(id, count);
                    } else if (count) {
                        item.received.append(reinterpret_cast<const char *>(bytes), count);
                    }
                    return 0;
                },
                NGHTTP3_ERR_CALLBACK_FAILURE);
        };
        out.deferred_consume = [](nghttp3_conn *, std::int64_t id, std::size_t count, void *data, void *) {
            static_cast<connection *>(data)->consume(id, count);
            return 0;
        };
        out.acked_stream_data = [](nghttp3_conn *, std::int64_t id, std::uint64_t count, void *data, void *) {
            if (auto *item = static_cast<connection *>(data)->find(id)) {
                item->acknowledge(count);
            }
            return 0;
        };
        out.stop_sending = [](nghttp3_conn *, std::int64_t id, std::uint64_t code, void *data, void *) {
            return ngtcp2_conn_shutdown_stream_read(static_cast<connection *>(data)->quic_, 0, id, code) ? NGHTTP3_ERR_CALLBACK_FAILURE
                                                                                                         : 0;
        };
        out.reset_stream = [](nghttp3_conn *, std::int64_t id, std::uint64_t code, void *data, void *) {
            return ngtcp2_conn_shutdown_stream_write(static_cast<connection *>(data)->quic_, 0, id, code)
                       ? NGHTTP3_ERR_CALLBACK_FAILURE
                       : 0;
        };
        out.shutdown = [](nghttp3_conn *, std::int64_t, void *data) {
            static_cast<connection *>(data)->going_away_ = true;
            return 0;
        };
        return out;
    }

    std::error_code connection::fail(int code) {
        if (!failure_) {
            switch (code) {
                case NGTCP2_ERR_IDLE_CLOSE:
                case NGTCP2_ERR_HANDSHAKE_TIMEOUT:
                    failure_ = error(std::errc::timed_out);
                    break;
                case NGTCP2_ERR_DRAINING:
                case NGTCP2_ERR_CLOSING:
                    failure_ = error(std::errc::connection_aborted);
                    break;
                case NGTCP2_ERR_CRYPTO:
                    failure_ = tls_error();
                    break;
                default:
                    failure_ = error(std::errc::protocol_error);
                    break;
            }
        }
        if (code != NGTCP2_ERR_IDLE_CLOSE && code != NGTCP2_ERR_DRAINING && code != NGTCP2_ERR_CLOSING) {
            close(close_code_);
        }
        return failure_;
    }

    void connection::close(std::uint64_t code) noexcept {
        if (!quic_ || close_sent_) {
            return;
        }
        close_sent_ = true;
        ngtcp2_ccerr detail{};
        ngtcp2_ccerr_default(&detail);
        ngtcp2_ccerr_set_application_error(&detail, code, nullptr, 0);
        std::uint8_t packet[1350];
        const auto count = ngtcp2_conn_write_connection_close(quic_, nullptr, nullptr, packet, sizeof(packet), &detail, timestamp());
        if (count > 0) {
            socket_.send({reinterpret_cast<const char *>(packet), static_cast<std::size_t>(count)}, peer_);
        }
    }

    std::error_code connection::flush() {
        std::uint8_t packet[1350];
        const auto now = timestamp();
        const auto quantum = ngtcp2_conn_get_send_quantum2(quic_);
        const auto datagram_size = (core::algorithm::min) (sizeof(packet), ngtcp2_conn_get_path_max_tx_udp_payload_size2(quic_));
        std::size_t transmitted_bytes = 0;
        std::size_t transmitted_packets = 0;

        for (int iteration = 0; iteration < 32; ++iteration) {
            if (transmitted_bytes && (transmitted_bytes >= quantum || quantum - transmitted_bytes < datagram_size)) {
                break;
            }
            nghttp3_vec http_data[8];
            ngtcp2_vec quic_data[8];
            std::int64_t id = -1;
            int fin = 0;
            const auto parts = http_ ? nghttp3_conn_writev_stream(http_, &id, &fin, http_data, 8) : 0;
            if (parts < 0) {
                close_code_ = nghttp3_err_infer_quic_app_error_code(static_cast<int>(parts));
                return fail(NGTCP2_ERR_CALLBACK_FAILURE);
            }
            for (nghttp3_ssize i = 0; i < parts; ++i) {
                quic_data[i] = {http_data[i].base, http_data[i].len};
            }
            ngtcp2_ssize payload = -1;
            const auto flags = fin ? NGTCP2_WRITE_STREAM_FLAG_FIN : NGTCP2_WRITE_STREAM_FLAG_NONE;
            const auto count = ngtcp2_conn_writev_stream(quic_, nullptr, nullptr, packet, sizeof(packet), &payload, flags, id,
                                                         quic_data, static_cast<std::size_t>(parts), now);
            if (count == NGTCP2_ERR_STREAM_DATA_BLOCKED) {
                nghttp3_conn_block_stream(http_, id);
                continue;
            }
            if (count == NGTCP2_ERR_STREAM_SHUT_WR || count == NGTCP2_ERR_STREAM_NOT_FOUND) {
                nghttp3_conn_shutdown_stream_write(http_, id);
                continue;
            }
            if (count < 0) {
                return fail(static_cast<int>(count));
            }
            if (payload >= 0 && id >= 0 && nghttp3_conn_add_write_offset(http_, id, static_cast<std::size_t>(payload))) {
                return fail(NGTCP2_ERR_CALLBACK_FAILURE);
            }
            if (!count) {
                break;
            }
            if (const auto sent = socket_.send({reinterpret_cast<const char *>(packet), static_cast<std::size_t>(count)}, peer_)) {
                return failure_ = sent;
            }
            transmitted_bytes += static_cast<std::size_t>(count);
            ++transmitted_packets;
        }

        ngtcp2_conn_update_pkt_tx_time(quic_, now);
        if (diagnostics_) {
            last_send_quantum_ = quantum;
            if (transmitted_packets) {
                ++send_batches_;
                peak_batch_packets_ = (core::algorithm::max) (peak_batch_packets_, transmitted_packets);
                peak_batch_bytes_ = (core::algorithm::max) (peak_batch_bytes_, transmitted_bytes);
            }
        }
        for (const auto &item: streams_) {
            if (item->output_error && !item->closed && !item->reset_sent) {
                reset(*item, item->output_error, NGHTTP3_H3_INTERNAL_ERROR);
            }
        }
        return {};
    }

    rain_fn connection::trace_timeout(const char *phase, const stream *item) const noexcept -> void {
        if (!diagnostics_ || !quic_) {
            return;
        }

        ngtcp2_conn_info info{};
        ngtcp2_conn_get_conn_info2(quic_, &info);
        std::fprintf(stderr,
                     "[rainy HTTP/3] %s timeout phase=%s stream=%lld read=%zu written=%zu "
                     "batches=%zu peak_packets=%zu peak_bytes=%zu quantum=%zu expiry_events=%zu "
                     "sent=%llu received=%llu lost=%llu in_flight=%llu pto_ns=%llu\n",
                     client_ ? "client" : "server", phase, static_cast<long long>(item ? item->id : -1), item ? item->read_bytes : 0,
                     item ? item->written : 0, send_batches_, peak_batch_packets_, peak_batch_bytes_, last_send_quantum_,
                     expiry_events_, static_cast<unsigned long long>(info.pkt_sent), static_cast<unsigned long long>(info.pkt_recv),
                     static_cast<unsigned long long>(info.pkt_lost), static_cast<unsigned long long>(info.bytes_in_flight),
                     static_cast<unsigned long long>(ngtcp2_conn_get_pto2(quic_)));
    }

    void connection::begin_shutdown() {
        if (stop_ && stop_->load() && shutdown_ == (implements::deadline::max) ()) {
            shutdown_ = clock::now() + shutdown_timeout_;
            if (http_) {
                nghttp3_conn_submit_shutdown_notice(http_);
                nghttp3_conn_shutdown(http_);
                flush();
            }
        }
    }

    std::error_code connection::yield_step(implements::deadline limit, io_lock &lock) {
        const auto result = step(limit);
        lock.unlock();
        foundation::concurrency::this_thread::yield();
        lock.lock();
        return result;
    }

    std::error_code connection::step(implements::deadline limit) {
        begin_shutdown();
        limit = (core::algorithm::min) (limit, shutdown_);
        if (failure_) {
            return failure_;
        }
        const auto current = clock::now();
        if (current >= limit) {
            return error(std::errc::timed_out);
        }
        const auto now = timestamp();
        if (ngtcp2_conn_get_expiry(quic_) <= now) {
            if (diagnostics_) {
                ++expiry_events_;
            }
            if (const auto expired = ngtcp2_conn_handle_expiry(quic_, now)) {
                return fail(expired);
            }
        }
        if (const auto sent = flush()) {
            return sent;
        }
        const auto expiry = ngtcp2_conn_get_expiry(quic_);
        auto wake = (core::algorithm::min) (limit, current + std::chrono::milliseconds{10});
        if (expiry <= now) {
            wake = current;
        } else if (expiry - now < 10 * NGTCP2_MILLISECONDS) {
            wake = (core::algorithm::min) (wake, current + std::chrono::nanoseconds{expiry - now});
        }
        string bytes;
        if (const auto received = read_(bytes, wake)) {
            return failure_ = received;
        }
        if (!bytes.empty()) {
            const auto path = path_for(local_, peer_);
            const auto received = ngtcp2_conn_read_pkt(quic_, &path, nullptr, reinterpret_cast<const std::uint8_t *>(bytes.data()),
                                                       bytes.size(), timestamp());
            if (received && received != NGTCP2_ERR_DISCARD_PKT) {
                return fail(received);
            }
        }
        return {};
    }

    void connection::reset(stream &item, std::error_code reason, std::uint64_t code) {
        if (reason == std::errc::timed_out && !item.reset_sent) {
            const auto *phase = client_ ? (item.final_headers ? "response-body" : "request/headers")
                                        : (item.input_end ? "response/ack" : "request-body");
            trace_timeout(phase, &item);
        }

        item.error = reason;
        item.discard = true;
        if (!item.closed && !item.reset_sent) {
            item.reset_sent = true;
            ngtcp2_conn_shutdown_stream(quic_, 0, item.id, code);
            nghttp3_conn_shutdown_stream_write(http_, item.id);
            nghttp3_conn_shutdown_stream_read(http_, item.id);
        }
        consume(item.id, item.received.size());
        item.received.clear();
    }

    std::error_code connection::next_body(stream &item, string &bytes, std::size_t maximum, io_lock *lock) {
        while (item.received.empty() && !item.input_end && !item.error && !item.closed) {
            if (const auto advanced = lock ? yield_step(item.limit, *lock) : step(item.limit)) {
                return advanced;
            }
        }
        if (item.error) {
            return item.error;
        }
        if (item.closed && !item.input_end) {
            return error(std::errc::connection_reset);
        }
        const auto count = (core::algorithm::min) (maximum, item.received.size());
        bytes = item.received.substr(0, count);
        item.received.erase(0, count);
        consume(item.id, count);
        return {};
    }

    nghttp3_ssize connection::read_output(nghttp3_conn *, std::int64_t id, nghttp3_vec *vec, std::size_t count, std::uint32_t *flags,
                                          void *data, void *) {
        try {
            return static_cast<connection *>(data)->find(id)->pull(vec, count, flags);
        } catch (...) {
            return NGHTTP3_ERR_CALLBACK_FAILURE;
        }
    }

    result connection::send(const request &message, implements::select_body_sink *select, implements::deadline limit) {
        foundation::concurrency::unique_lock lock(mutex_);
        while (!http_ || !ngtcp2_conn_get_handshake_completed(quic_)) {
            if (const auto advanced = yield_step(limit, lock)) {
                if (advanced == std::errc::timed_out) {
                    trace_timeout("handshake");
                }
                return advanced;
            }
        }
        if (!verify_name_.empty()) {
            if (!verify_ssl_name(ssl_, verify_name_)) {
                close();
                return failure_ = tls_error();
            }
            verify_name_.clear();
        }
        if (going_away_) {
            return error(std::errc::connection_aborted);
        }
        for (auto it = streams_.begin(); it != streams_.end();) {
            it = (*it)->closed ? streams_.erase(it) : it + 1;
        }
        const bool upload = implements::body_access::upload(message);
        if (upload) {
            for (const auto &[name, value]: message.headers()) {
                if (implements::ascii_iequals(name, "content-length") || implements::ascii_iequals(name, "transfer-encoding")) {
                    return error(std::errc::invalid_argument);
                }
            }
        }
        header_fields fields;
        if (!encode_request(message, fields)) {
            return error(std::errc::invalid_argument);
        }
        auto native = native_fields(fields);
        std::int64_t id{};
        while (true) {
            const auto open = ngtcp2_conn_open_bidi_stream(quic_, &id, nullptr);
            if (!open) {
                break;
            }
            if (open != NGTCP2_ERR_STREAM_ID_BLOCKED) {
                return fail(open);
            }
            if (const auto advanced = yield_step(limit, lock)) {
                if (advanced == std::errc::timed_out) {
                    trace_timeout("stream-open");
                }
                return advanced;
            }
        }
        add(id);
        const auto retained = streams_.back();
        auto &item = *retained;
        item.limit = limit;
        item.method = message.method();
        if (upload) {
            auto source = implements::body_access::take(message);
            if (!source) {
                reset(item, error(std::errc::protocol_not_supported));
                return item.error;
            }
            item.output.swap(source);
        } else {
            item.buffered_output = message.body();
        }
        const nghttp3_data_reader body{read_output};
        item.output_finished = !item.output && item.buffered_output.empty();
        const auto submitted =
            nghttp3_conn_submit_request(http_, id, native.data(), native.size(), item.output_finished ? nullptr : &body, nullptr);
        if (submitted) {
            reset(item, error(std::errc::protocol_error));
            return item.error;
        }
        while (!item.final_headers && !item.error && !item.closed) {
            if (const auto advanced = yield_step(limit, lock)) {
                reset(item, advanced);
                return advanced;
            }
        }
        if (item.error || !item.final_headers) {
            const auto reason = item.error ? item.error : error(std::errc::connection_reset);
            reset(item, reason);
            flush();
            return reason;
        }
        string bytes;
        string collected;
        lock.unlock();
        auto *sink = select ? (*select)(item.incoming_response) : nullptr;
        lock.lock();
        while (true) {
            if (const auto advanced = next_body(item, bytes, implements::body_block_size, &lock)) {
                reset(item, advanced);
                flush();
                return advanced;
            }
            if (bytes.empty()) {
                break;
            }
            if (sink) {
                lock.unlock();
                const auto reason = implements::push_body(*sink, bytes);
                lock.lock();
                if (reason) {
                    reset(item, reason);
                    flush();
                    return reason;
                }
            } else if (!select) {
                collected.append(bytes.data(), bytes.size());
            }
        }
        item.incoming_response.body(collected);
        if (!item.output_finished && !item.closed) {
            nghttp3_conn_shutdown_stream_write(http_, item.id);
            ngtcp2_conn_shutdown_stream_write(quic_, 0, item.id, NGHTTP3_H3_REQUEST_CANCELLED);
            item.output = nullptr;
            flush();
        }
        if (clock::now() >= limit) {
            reset(item, error(std::errc::timed_out));
            flush();
            return item.error;
        }
        return utility::move(item.incoming_response);
    }

    std::error_code connection::reply(stream &item, const implements::request_dispatch &dispatch, const server_options &options) {
        item.dispatched = true;
        core::memory::shared_ptr<implements::body_stream> input;
        response response_message;
        if (item.rejected) {
            response_message = response{item.oversized_header ? http_code::request_header_fields_too_large : http_code::bad_request};
        } else if (item.extended_connect) {
            response_message = response{http_code::not_implemented};
        } else if (item.method == "CONNECT") {
            response_message = response{http_code::method_not_allowed};
        } else if (const auto expect = item.incoming_request.header("expect");
                   !expect.empty() && !implements::ascii_iequals(expect, "100-continue")) {
            response_message = response{http_code::expectation_failed};
        } else {
            if (const auto expect = item.incoming_request.header("expect"); !expect.empty() && !item.input_end) {
                header_fields fields;
                encode_response(response{http_code::continue_}, fields, false);
                const auto interim = native_fields(fields);
                if (nghttp3_conn_submit_info(http_, item.id, interim.data(), interim.size())) {
                    reset(item, error(std::errc::protocol_error));
                    return {};
                }
            }
            if (item.method != "HEAD" && (!item.input_end || !item.received.empty() || item.error)) {
                input = implements::body_access::attach(
                    item.incoming_request, [&](string &bytes, std::size_t maximum) { return next_body(item, bytes, maximum); });
            }
            try {
                response_message = dispatch(item.incoming_request);
            } catch (...) {
                response_message = response{http_code::internal_server_error};
            }
            implements::body_access::expire(input);
            if (item.error == std::errc::message_size || implements::body_access::error(input) == std::errc::message_size) {
                response_message = response{http_code::payload_too_large};
            } else if (const auto read = implements::body_access::error(input)) {
                reset(item, read);
                return {};
            }
        }
        if (item.closed) {
            return {};
        }
        if (static_cast<unsigned>(response_message.status()) < 200) {
            response_message = response{http_code::internal_server_error};
        }
        item.discard = true;
        consume(item.id, item.received.size());
        item.received.clear();
        const auto status = response_message.status();
        const auto send_body = permits_body(item.method, status);
        header_fields fields;
        if (!encode_response(response_message, fields,
                             status == http_code::not_modified || (item.method == "HEAD" && status != http_code::no_content))) {
            fields.clear();
            response_message = response{http_code::internal_server_error};
            encode_response(response_message, fields, false);
        }
        if (send_body) {
            auto source = implements::body_access::take(response_message);
            item.output.swap(source);
            item.buffered_output = response_message.body();
            item.output_limit = options.max_response_body_size;
        }
        auto native = native_fields(fields);
        const nghttp3_data_reader body{read_output};
        if (nghttp3_conn_submit_response(http_, item.id, native.data(), native.size(),
                                         (item.output || !item.buffered_output.empty()) ? &body : nullptr)) {
            reset(item, error(std::errc::protocol_error));
        }
        return {};
    }

    std::error_code connection::serve(const implements::request_dispatch &dispatch, const core::concurrency::atomic<bool> &stop,
                                      const server_options &options) {
        stop_ = &stop;
        shutdown_timeout_ = options.shutdown_timeout;
        while (!failure_) {
            begin_shutdown();
            if (clock::now() >= shutdown_ || (stop.load() && streams_.empty())) {
                close();
                break;
            }
            if (const auto advanced = step(shutdown_)) {
                close();
                return advanced;
            }
            for (std::size_t i = 0; i < streams_.size(); ++i) {
                const auto item = streams_[i];
                if (!item->closed && !item->dispatched && item->final_headers) {
                    reply(*item, dispatch, options);
                }
                if (!item->closed && clock::now() >= item->limit) {
                    reset(*item, error(std::errc::timed_out));
                }
            }
            for (auto it = streams_.begin(); it != streams_.end();) {
                it = (*it)->closed ? streams_.erase(it) : it + 1;
            }
        }
        return failure_;
    }
}
