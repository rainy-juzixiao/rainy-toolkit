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
#include <rainy/networking/http/implements/http1/writer.hpp>
#include <rainy/networking/http/implements/proxy_env.hpp>
#include <limits>

namespace rainy::networking::http::http1 {
    namespace {

        core::memory::nebula_ptr<connection> open_connection(const origin &key, const client_tls_options &options,
                                                            const implements::proxy_target *proxy, bool tunnel,
                                                            const implements::deadline limit, std::error_code &error) {
            auto stream = core::memory::make_nebula<connection>();
            stream->set_deadline(limit);
            if (proxy) {
                if ((error = implements::connect_proxy(*stream, *proxy, key.host, key.port, tunnel))) {
                    return {};
                }
            } else if ((error = stream->connect(key.host, key.port))) {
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
            client_backend(client_options options, implements::proxy_routes routes) :
                options_(utility::move(options)), proxies_(utility::move(routes)) {
            }

            result send(const request &message, const implements::deadline limit) override {
                return send_body(message, nullptr, limit);
            }

            result send(const request &message, implements::select_body_sink &select, const implements::deadline limit) override {
                return send_body(message, &select, limit);
            }

            result send_body(const request &message, implements::select_body_sink *select, const implements::deadline limit) {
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
                const auto *proxy = proxies_.select(target.scheme(), target.host(), key.port);
                const bool tunnel = proxy && (tls || proxy->tunnel || proxy->kind == proxy_kind::socks5);
                const bool forward = proxy && !tunnel;
                const bool upload = implements::body_access::upload(message);
                core::text::string wire;
                if (upload && (message.version() != http_version::http_1_1 || has_body_framing(message.headers()))) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
                if (upload || forward) {
                    auto transmitted = message;
                    auto fields = message.headers();
                    if (forward) {
                        if (target.form() == request_target_form::asterisk) {
                            transmitted.target(request_target{target}.path("").form(request_target_form::absolute));
                        } else if (message.method() != "CONNECT") {
                            transmitted.target(request_target{target}.form(request_target_form::absolute));
                        }
                        if (proxy->has_credentials()) {
                            fields.push_back({"Proxy-Authorization", implements::proxy_authorization(*proxy)});
                        }
                    }
                    if (upload) {
                        fields.push_back({"Transfer-Encoding", "chunked"});
                    }
                    transmitted.headers(utility::move(fields));
                    wire = upload ? encode_request_head(transmitted, error) : encode_request(transmitted, error);
                } else {
                    wire = encode_request(message, error);
                }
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
                    stream = open_connection(key, options_.tls, proxy, tunnel, limit, error);
                    if (!stream) {
                        return error;
                    }
                }
                auto source = upload ? implements::body_access::take(message) : body_source{};
                if (upload && !source) {
                    return std::make_error_code(std::errc::protocol_not_supported);
                }
                stream->set_deadline(limit);
                auto written = write_wire(*stream, wire, error);
                if (!upload && reused && !tls && error && written == 0 && error != std::errc::timed_out) {
                    stream.reset();
                    stream = open_connection(key, options_.tls, proxy, tunnel, limit, error);
                    if (!stream) {
                        return error;
                    }
                    written = write_wire(*stream, wire, error);
                }
                if (error || written != wire.size()) {
                    return read_error(error);
                }

                if (upload) {
                    if (const auto upload_error = write_stream_body(*stream, source, true, 0)) {
                        stream->abort();
                        return upload_error;
                    }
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

                const auto limit_size = options_.max_response_body_size ? options_.max_response_body_size
                                                                        : (std::numeric_limits<std::size_t>::max)();
                core::text::string body;
                std::error_code sink_error;
                auto *sink = select ? (*select)(reply) : nullptr;
                if (!select && framing == response_framing::content_length) {
                    implements::reserve_body_hint(body, length, limit_size);
                }
                body_sink consume = [&](core::text::string_view bytes) -> std::error_code {
                    if (!select) {
                        sink_error = implements::append_body(body, bytes, limit_size);
                    } else if (sink) {
                        sink_error = implements::push_body(*sink, bytes);
                    }
                    return sink_error;
                };
                body_reader reader(*stream, framing, length, limit_size);
                if (const auto read = reader.consume(consume)) {
                    stream->abort();
                    return sink_error ? sink_error : read_error(read);
                }
                if (framing == response_framing::chunked) {
                    auto headers = reply.headers();
                    implements::decoded_chunked_headers(headers, reader.total());
                    reply.headers(utility::move(headers));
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
            const implements::proxy_routes proxies_;
            connection_pool pool_;
            core::concurrency::atomic<http_version> version_{http_version::http_1_1};
        };
    }

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(client_options options, implements::proxy_routes routes) {
        if (options.protocol == protocol_policy::automatic || options.protocol == protocol_policy::http_1_1_only) {
            return core::memory::make_nebula<client_backend>(utility::move(options), utility::move(routes));
        }
        return {};
    }
    void seed_client_connection(implements::client_backend &backend, const request_target &target,
                                core::memory::nebula_ptr<connection> stream) {
        static_cast<client_backend &>(backend).seed(target, utility::move(stream));
    }

}
