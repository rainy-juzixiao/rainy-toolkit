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
#include <rainy/networking/http/implements/http3/connection.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::http3 {
    namespace {
        struct origin_session {
            explicit origin_session(address origin) : destination(utility::move(origin)) {
            }

            address destination;
            udp_socket socket;
            udp_address local, peer;
            core::memory::nebula_ptr<connection> session;
            foundation::concurrency::mutex mutex;
            std::size_t active{};
            implements::deadline idle_since{};
        };

        class client_backend final : public implements::client_backend {
        public:
            explicit client_backend(client_options options) : options_(utility::move(options)) {
            }

            std::error_code initialize() {
                return tls_.client(options_.tls);
            }

            result send(const request &message, implements::deadline limit) override {
                return send_request(message, nullptr, limit);
            }

            result send(const request &message, implements::select_body_sink &select, implements::deadline limit) override {
                return send_request(message, &select, limit);
            }

            void close_idle() noexcept override {
                foundation::concurrency::unique_lock registry_lock(mutex_);
                for (const auto &origin: origins_) {
                    foundation::concurrency::unique_lock lock(origin->mutex);
                    if (origin->active == 0 && origin->session) {
                        origin->session->close();
                        origin->session.reset();
                        origin->socket.close();
                    }
                }
            }

            http_version negotiated_version() const noexcept override {
                return http_version::http_3;
            }

        private:
            core::memory::shared_ptr<origin_session> endpoint(const request_target &target) {
                const auto port = target.port() ? *target.port() : std::uint16_t{443};
                foundation::concurrency::unique_lock lock(mutex_);
                for (const auto &origin: origins_) {
                    if (origin->destination.port == port && implements::ascii_iequals(origin->destination.host, target.host())) {
                        return origin;
                    }
                }
                auto created = core::memory::make_shared<origin_session>(address{target.host(), port});
                origins_.push_back(created);
                return created;
            }

            result send_request(const request &message, implements::select_body_sink *select, implements::deadline limit) {
                const auto &target = message.target();
                if (target.scheme() != "https" || options_.proxy) {
                    return std::make_error_code(std::errc::protocol_not_supported);
                }
                if (target.host().empty() || (target.port() && !*target.port())) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
                const auto session = endpoint(target);
                auto &origin = *session;
                foundation::concurrency::unique_lock lock(origin.mutex);
                const auto now = std::chrono::steady_clock::now();
                if (now >= limit) {
                    return std::make_error_code(std::errc::timed_out);
                }
                if (origin.active == 0 && origin.session &&
                    (!origin.session->reusable() || now - origin.idle_since >= std::chrono::seconds{60})) {
                    origin.session->close();
                    origin.session.reset();
                }
                if (!origin.session) {
                    if (const auto open = origin.socket.open(origin.destination, origin.local, &origin.peer)) {
                        return open;
                    }
                    auto connection_ = core::memory::make_nebula<connection>(
                        origin.socket, origin.local, origin.peer, [&](core::text::string &packet, implements::deadline wake) {
                            udp_address sender;
                            const auto read = origin.socket.read(packet, sender, wake);
                            if (!read && !packet.empty() && !(sender == origin.peer)) {
                                packet.clear();
                            }
                            return read;
                        });
                    if (const auto started = connection_->start_client(tls_.value, options_.tls, target.host(), options_)) {
                        return started;
                    }
                    origin.session = utility::move(connection_);
                }
                ++origin.active;
                lock.unlock();
                struct activity_guard {
                    origin_session &value;
                    ~activity_guard() {
                        foundation::concurrency::unique_lock lock(value.mutex);
                        if (--value.active == 0) {
                            value.idle_since = std::chrono::steady_clock::now();
                        }
                    }
                } guard{origin};
                return origin.session->send(message, select, limit);
            }

            const client_options options_;
            tls_context tls_;
            foundation::concurrency::mutex mutex_;
            core::collections::vector<core::memory::shared_ptr<origin_session>> origins_;
        };
    }

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(const client_options &options, std::error_code &error) {
        auto backend = core::memory::make_nebula<client_backend>(options);
        error = backend->initialize();
        if (error) {
            return {};
        }
        return backend;
    }
}
