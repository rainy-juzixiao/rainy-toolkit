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
#include <rainy/networking/http/implements/http1/pool.hpp>

namespace rainy::networking::http::http1 {
    namespace {

        core::memory::nebula_ptr<connection> open_connection(const origin &key, const client_tls_options &options,
                                                             const implements::deadline limit, std::error_code &error) {
            auto stream = core::memory::make_nebula<connection>();
            stream->set_deadline(limit);
            if ((error = stream->connect(key.host, key.port))) {
                if (error != std::errc::timed_out) {
                    error = std::make_error_code(std::errc::not_connected);
                }
                return {};
            }
            if (key.tls) {
#if RAINY_HAS_OPENSSL
                try {
                    if (foundation::io::net::ssl::context context(foundation::io::net::ssl::method::tls_client);
                        ((error = configure_tls(context, options))) ||
                        ((error = stream->handshake(context, options.server_name.empty() ? key.host : options.server_name,
                                                    options.verify_hostname)))) {
                        return {};
                    }
                } catch (const std::system_error &) {
                    error = foundation::io::net::implements::make_error_code(
                        foundation::io::net::implements::transport_error::tls_failure);
                    return {};
                }
#else
                static_cast<void>(options);
                error =
                    foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
                return {};
#endif
            }
            return stream;
        }

        bool keep_alive(const header_fields &headers, const http_version version) {
            return !implements::has_connection_option(headers, "close") &&
                   (version == http_version::http_1_1 || implements::has_connection_option(headers, "keep-alive"));
        }

        std::error_code read_error(const std::error_code error) {
            if (error == std::errc::timed_out || error == std::errc::message_size ||
                error ==
                    foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure)) {
                return error;
            }
            if (error == std::errc::invalid_argument || error == std::errc::protocol_error) {
                return std::make_error_code(std::errc::protocol_error);
            }
            return std::make_error_code(std::errc::not_connected);
        }

        class client_backend final : public implements::client_backend {
        public:
            explicit client_backend(client_options options) : options_(utility::move(options)) {
            }

            result send(const request &message, const implements::deadline limit) override {
                if (std::chrono::steady_clock::now() >= limit) {
                    return std::make_error_code(std::errc::timed_out);
                }
                const auto &target = message.target();
                const bool tls = target.scheme() == "https";
                if ((!tls && target.scheme() != "http") || target.host().empty() || (target.port() && *target.port() == 0)) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
                const origin key{target.host().to_lower_copy(), target.port() ? *target.port() : static_cast<std::uint16_t>(tls ? 443 : 80), tls}; // NOLINT
                std::error_code error;
                const auto wire = encode_request(message, error);
                if (error) {
                    return error;
                }

                const connection_pool::reservation slot(pool_, key, limit, error);
                if (error) {
                    return error;
                }
                auto stream = pool_.take(key);
                const bool reused = static_cast<bool>(stream);
                if (!stream) {
                    stream = open_connection(key, options_.tls, limit, error);
                    if (!stream) {
                        return error;
                    }
                }
                stream->set_deadline(limit);
                auto written = write_wire(*stream, wire, error);
                if (reused && !tls && error && written == 0 && error != std::errc::timed_out) {
                    stream.reset();
                    stream = open_connection(key, options_.tls, limit, error);
                    if (!stream) {
                        return error;
                    }
                    written = write_wire(*stream, wire, error);
                }
                if (error || written != wire.size()) {
                    return read_error(error);
                }

                response reply;
                std::size_t length{};
                response_framing framing{};
                for (;;) {
                    const auto head = stream->input.head(*stream, error, 65536);
                    if (error) {
                        return read_error(error);
                    }
                    if (!parse_response_head({head.data(), head.size()}, reply, length, framing,
                                             {message.method().data(), message.method().size()}, error)) {
                        return std::make_error_code(std::errc::protocol_error);
                    }
                    if (reply.status() == http_code::switching_protocols || framing == response_framing::tunnel) {
                        return std::make_error_code(std::errc::operation_not_supported);
                    }
                    if (static_cast<unsigned int>(reply.status()) >= 200) {
                        break;
                    }
                }

                const auto limit_size = options_.max_response_body_size;
                core::text::string body;
                switch (framing) {
                    case response_framing::chunked:
                        body = stream->input.chunked_body(*stream, error, limit_size);
                        if (!error) {
                            auto headers = reply.headers();
                            implements::decoded_chunked_headers(headers, body.size());
                            reply.headers(utility::move(headers));
                        }
                        break;
                    case response_framing::content_length:
                        if (length > limit_size) {
                            return std::make_error_code(std::errc::message_size);
                        }
                        body = stream->input.body(*stream, length, error);
                        break;
                    case response_framing::close_delimited:
                        body = stream->input.until_eof(*stream, error, limit_size);
                        break;
                    default:
                        break;
                }
                if (error) {
                    return read_error(error);
                }
                if (std::chrono::steady_clock::now() >= limit) {
                    return std::make_error_code(std::errc::timed_out);
                }

                reply.body({body.data(), body.size()});
                version_.store(reply.version());
                if (framing != response_framing::close_delimited && keep_alive(message.headers(), message.version()) &&
                    keep_alive(reply.headers(), reply.version())) {
                    pool_.put(key, utility::move(stream));
                }
                return reply;
            }

            void close_idle() noexcept override {
                pool_.clear();
            }

            void seed(const request_target &target, core::memory::nebula_ptr<connection> stream) {
                const origin key{target.host().to_lower_copy(), target.port() ? *target.port() : static_cast<std::uint16_t>(443), true}; // NOLINT
                pool_.put(key, utility::move(stream));
            }

            http_version negotiated_version() const noexcept override {
                return version_.load();
            }

        private:
            const client_options options_;
            connection_pool pool_;
            core::concurrency::atomic<http_version> version_{http_version::http_1_1};
        };
    }

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(client_options options) {
        if (options.protocol == protocol_policy::automatic || options.protocol == protocol_policy::http_1_1_only) {
            return core::memory::make_nebula<client_backend>(utility::move(options));
        }
        return {};
    }
    void seed_client_connection(implements::client_backend &backend, const request_target &target,
                                core::memory::nebula_ptr<connection> stream) {
        static_cast<client_backend &>(backend).seed(target, utility::move(stream));
    }

}
