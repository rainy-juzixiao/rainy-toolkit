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
#include <cstdio>
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/foundation/concurrency/condition_variable.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/http3/connection.hpp>

namespace rainy::networking::http::http3 {
    namespace {
        using core::text::string;
        using core::text::string_view;
        constexpr std::size_t cid_length = 16;
        constexpr std::size_t routing_prefix = 8;
        constexpr std::size_t worker_limit = 64;
        constexpr std::size_t packet_limit = 128;
        constexpr auto poll_interval = std::chrono::milliseconds{10};

        struct worker {
            worker(udp_socket &socket, const udp_address &local, const udp_address &source, const ngtcp2_pkt_hd &initial,
                   const ngtcp2_cid &source_id, const server_options &options, SSL_CTX *tls) :
                peer(source), original_id(initial.dcid), local_id(source_id),
                session(socket, local, peer,
                        [this](string &packet, implements::deadline wake) {
                            foundation::concurrency::unique_lock lock(mutex);
                            if (ready.wait_until(lock, wake, [&] { return !inbox.empty(); })) {
                                packet = utility::move(inbox.front());
                                inbox.erase(inbox.begin());
                            }
                            return std::error_code{};
                        }),
                initialization(session.start_server(tls, options, initial, local_id)) {
            }

            ~worker() {
                if (thread.joinable()) {
                    thread.join();
                }
            }

            void enqueue(string packet) {
                foundation::concurrency::unique_lock lock(mutex);
                if (inbox.size() < packet_limit) {
                    inbox.push_back(utility::move(packet));
                    if (diagnostics) {
                        peak_inbox = (core::algorithm::max) (peak_inbox, inbox.size());
                    }
                    ready.notify_one();
                } else if (diagnostics) {
                    ++dropped_packets;
                }
            }

            bool matches(const ngtcp2_version_cid &ids, const udp_address &sender) const {
                if (!(sender == peer)) {
                    return false;
                }
                const string_view dcid{reinterpret_cast<const char *>(ids.dcid), ids.dcidlen};
                const string_view original{reinterpret_cast<const char *>(original_id.data), original_id.datalen};
                const string_view local{reinterpret_cast<const char *>(local_id.data), routing_prefix};
                return dcid == original || (ids.dcidlen == cid_length && dcid.starts_with(local));
            }

            void start(const implements::request_dispatch &dispatch, const core::concurrency::atomic<bool> &stop,
                       const server_options &options) {
                thread.start([this, &dispatch, &stop, &options] {
                    try {
                        session.serve(dispatch, stop, options);
                    } catch (...) {
                        session.close(NGHTTP3_H3_INTERNAL_ERROR);
                    }
                    if (diagnostics) {
                        foundation::concurrency::unique_lock lock(mutex);
                        std::fprintf(stderr, "[rainy HTTP/3] server inbox peak=%zu dropped=%zu\n", peak_inbox, dropped_packets);
                    }
                    finished.store(true);
                });
            }

            const udp_address peer;
            const ngtcp2_cid original_id;
            const ngtcp2_cid local_id;
            foundation::concurrency::mutex mutex;
            foundation::concurrency::condition_variable ready;
            core::collections::vector<string> inbox;
            const bool diagnostics = diagnostics_enabled();
            std::size_t peak_inbox{};
            std::size_t dropped_packets{};
            connection session;
            std::error_code initialization;
            core::concurrency::atomic<bool> finished{false};
            foundation::concurrency::thread thread;
        };

        class server_backend final : public implements::server_backend {
        public:
            explicit server_backend(server_options options) : options_(utility::move(options)) {
            }

            std::error_code initialize() {
                return tls_.server(*options_.tls);
            }

            std::error_code bind(const address &endpoint) override {
                foundation::concurrency::unique_lock lock(mutex_);
                if (bound_ || serving_) {
                    return std::make_error_code(std::errc::address_in_use);
                }
                if (const auto result = socket_.open(endpoint, local_)) {
                    return result;
                }
                bound_ = true;
                stopping_.store(false);
                return {};
            }

            address local_address() const noexcept override {
                foundation::concurrency::unique_lock lock(mutex_);
                return bound_ ? public_address(local_) : address{};
            }

            void stop() noexcept override {
                stopping_.store(true);
            }

            std::error_code serve(implements::request_dispatch dispatch) override {
                {
                    foundation::concurrency::unique_lock lock(mutex_);
                    if (!bound_ || serving_) {
                        return std::make_error_code(serving_ ? std::errc::operation_in_progress : std::errc::not_connected);
                    }
                    serving_ = true;
                }
                core::collections::vector<core::memory::nebula_ptr<worker>> workers;
                std::error_code failure;
                try {
                    while (!stopping_.load() || !workers.empty()) {
                        for (auto current = workers.begin(); current != workers.end();) {
                            current = (*current)->finished.load() ? workers.erase(current) : current + 1;
                        }
                        if (stopping_.load() && workers.empty()) {
                            break;
                        }
                        string packet;
                        udp_address sender;
                        failure = socket_.read(packet, sender, std::chrono::steady_clock::now() + poll_interval);
                        if (failure) {
                            break;
                        }
                        if (packet.empty()) {
                            continue;
                        }
                        const auto *bytes = reinterpret_cast<const std::uint8_t *>(packet.data());
                        ngtcp2_version_cid ids{};
                        if (ngtcp2_pkt_decode_version_cid(&ids, bytes, packet.size(), cid_length)) {
                            continue;
                        }
                        worker *selected{};
                        for (auto &entry: workers) {
                            if (entry->matches(ids, sender)) {
                                selected = entry.get();
                                break;
                            }
                        }
                        if (selected) {
                            selected->enqueue(utility::move(packet));
                        } else if (!stopping_.load() && workers.size() < worker_limit && ids.version == NGTCP2_PROTO_VER_V1) {
                            ngtcp2_pkt_hd initial{};
                            ngtcp2_cid source{};
                            source.datalen = cid_length;
                            if (ngtcp2_accept(&initial, bytes, packet.size()) || !random_bytes(source.data, source.datalen)) {
                                continue;
                            }
                            auto created =
                                core::memory::make_nebula<worker>(socket_, local_, sender, initial, source, options_, tls_.value);
                            if (!created->initialization) {
                                created->enqueue(utility::move(packet));
                                workers.push_back(utility::move(created));
                                workers.back()->start(dispatch, stopping_, options_);
                            }
                        }
                    }
                } catch (...) {
                    failure = std::make_error_code(std::errc::io_error);
                }
                stopping_.store(true);
                workers.clear();
                {
                    foundation::concurrency::unique_lock lock(mutex_);
                    socket_.close();
                    serving_ = false;
                    bound_ = false;
                }
                return failure;
            }

        private:
            const server_options options_;
            tls_context tls_;
            mutable foundation::concurrency::mutex mutex_;
            udp_socket socket_;
            udp_address local_{};
            core::concurrency::atomic<bool> stopping_{false};
            bool bound_{};
            bool serving_{};
        };
    }

    core::memory::nebula_ptr<implements::server_backend> make_server_backend(const server_options &options, std::error_code &error) {
        if (!options.tls || options.tls->certificate_chain_file.empty() || options.tls->private_key_file.empty()) {
            error = std::make_error_code(std::errc::invalid_argument);
            return {};
        }
        auto backend = core::memory::make_nebula<server_backend>(options);
        error = backend->initialize();
        if (error) {
            return {};
        }
        return backend;
    }
}
