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
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/implements/proxy_env.hpp>
#if RAINY_HAS_HTTP3
#include <rainy/networking/http/implements/http3/connection.hpp>
#endif

namespace rainy::networking::http::implements {
    namespace {
        class http_feature_category final : public std::error_category {
        public:
            const char *name() const noexcept override { return "rainy.networking.http.feature"; }
            std::string message(int value) const override {
                return value == static_cast<int>(feature_error::http3_unavailable)
                           ? "HTTP/3 is not available in this build" : "Unknown HTTP feature error";
            }
        };

        class default_protocol_factory final : public protocol_factory {
        public:
            core::memory::nebula_ptr<client_backend> make_client(const core::text::string &, const core::text::string &, std::uint16_t,
                                                                 const client_options &options, std::error_code &error) override {
                error.clear();
                switch (options.protocol) {
                    case protocol_policy::http_1_1_only:
                        return http1::make_client_backend(options, proxy_routes(options.proxy));
                    case protocol_policy::http_2_only:
                    case protocol_policy::automatic:
                        return http2::make_client_backend(options, proxy_routes(options.proxy));
                    case protocol_policy::http_3_only:
#if RAINY_HAS_HTTP3
                        return http3::make_client_backend(options, error);
#else
                        error = make_error_code(feature_error::http3_unavailable);
                        return {};
#endif
                }
                error = std::make_error_code(std::errc::protocol_not_supported);
                return {};
            }

            core::memory::nebula_ptr<server_backend> make_server(const server_options &options, std::error_code &error) override {
                switch (options.protocol) {
                    case protocol_policy::http_1_1_only:
                        return http1::make_server_backend(options, error);
                    case protocol_policy::http_2_only:
                    case protocol_policy::automatic:
                        return http2::make_server_backend(options, error);
                    case protocol_policy::http_3_only:
#if RAINY_HAS_HTTP3
                        return http3::make_server_backend(options, error);
#else
                        error = make_error_code(feature_error::http3_unavailable);
                        return {};
#endif
                }
                error = std::make_error_code(std::errc::protocol_not_supported);
                return {};
            }
        };
    }

    const std::error_category &feature_category() noexcept {
        static const http_feature_category category;
        return category;
    }

    std::error_code make_error_code(feature_error value) noexcept {
        return {static_cast<int>(value), feature_category()};
    }

    protocol_factory &protocols() noexcept {
        static default_protocol_factory factory;
        return factory;
    }
}
