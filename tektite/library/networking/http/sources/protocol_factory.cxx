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
            rain_fn name() const noexcept -> const char * override {
                return "rainy.networking.http.feature";
            }

            rain_fn message(int value) const -> std::string override {
                return value == static_cast<int>(feature_error::http3_unavailable) ? "HTTP/3 is not available in this build"
                                                                                   : "Unknown HTTP feature error";
            }
        };

        class default_protocol_factory final : public protocol_factory {
        public:
            rain_fn make_client(const core::text::string &, const core::text::string &, std::uint16_t, const client_options &options,
                                std::error_code &error) -> core::memory::nebula_ptr<client_backend> override {
                error.clear();
#if !RAINY_HAS_COMPRESSION
                if (options.auto_decompress) {
                    error = std::make_error_code(std::errc::protocol_not_supported);
                    return {};
                }
#endif
                switch (options.protocol) {
                    case protocol_policy::http_1_1_only:
                        return http1::make_client_backend(options, proxy_routes(options.proxy));
                    case protocol_policy::http_2_only:
                    case protocol_policy::automatic:
                        if (!http2::validate_options(options.http2)) {
                            error = std::make_error_code(std::errc::invalid_argument);
                            return {};
                        }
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

            rain_fn make_server(const server_options &options, std::error_code &error)
                -> core::memory::nebula_ptr<server_backend> override {
#if !RAINY_HAS_COMPRESSION
                if (options.enable_compression) {
                    error = std::make_error_code(std::errc::protocol_not_supported);
                    return {};
                }
#endif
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

    rain_fn feature_category() noexcept -> const std::error_category & {
        static const http_feature_category category;
        return category;
    }

    rain_fn make_error_code(feature_error value) noexcept -> std::error_code {
        return {static_cast<int>(value), feature_category()};
    }

    rain_fn protocols() noexcept -> protocol_factory & {
        static default_protocol_factory factory;
        return factory;
    }
}
