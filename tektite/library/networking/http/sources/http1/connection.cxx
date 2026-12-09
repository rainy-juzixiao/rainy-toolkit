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

namespace rainy::networking::http::http1 {

    std::size_t write_wire(connection &stream, const core::text::string &wire, std::error_code &error) {
        return foundation::io::write(stream, foundation::io::const_buffer{wire.data(), wire.size()}, error);
    }

    std::error_code listener::bind(const address &requested, address &bound) {
        foundation::io::net::implements::transport_address actual;
        const auto error = deadline_listener::bind({requested.host, requested.port}, actual); // NOLINT
        if (!error) {
            bound = {utility::move(actual.host), actual.port}; // NOLINT
        }
        return error;
    }

    core::memory::nebula_ptr<connection> listener::accept(const core::concurrency::atomic<bool> &stop,
                                                          const implements::deadline limit,
                                                          std::error_code &error) {
        auto stream = core::memory::make_nebula<connection>();
        error = deadline_listener::accept(*stream, stop, limit);
        return error ? core::memory::nebula_ptr<connection>{} : utility::move(stream);
    }

    std::error_code configure_tls(foundation::io::net::ssl::context &context, const client_tls_options &options) {
#if RAINY_HAS_OPENSSL
        context.set_alpn_protos({"http/1.1"});
        context.set_verify_mode(options.verify_peer ? foundation::io::net::ssl::verify_mode::peer
                                                    : foundation::io::net::ssl::verify_mode::none);
        if (options.verify_peer) {
            if (const auto error = foundation::io::net::implements::load_tls_trust(context, options.ca_file)) {
                return error;
            }
        }
        return foundation::io::net::implements::load_tls_identity(context, options.client_certificate_file,
                                                                  options.client_private_key_file, false);
#else
        static_cast<void>(context);
        static_cast<void>(options);
        return foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
#endif
    }

    std::error_code configure_tls(foundation::io::net::ssl::context &context, const server_tls_options &options) {
#if RAINY_HAS_OPENSSL
        if (options.require_client_certificate && options.ca_file.empty()) {
            return foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
        }
        if (!options.ca_file.empty()) {
            if (const auto error = foundation::io::net::implements::load_tls_trust(context, options.ca_file)) {
                return error;
            }
        }
        context.set_verify_mode(options.require_client_certificate
                                    ? foundation::io::net::ssl::verify_mode::peer |
                                          foundation::io::net::ssl::verify_mode::fail_if_no_peer_cert
                                    : foundation::io::net::ssl::verify_mode::none);
        return foundation::io::net::implements::load_tls_identity(context, options.certificate_chain_file, options.private_key_file,
                                                                  true);
#else
        static_cast<void>(context);
        static_cast<void>(options);
        return foundation::io::net::implements::make_error_code(foundation::io::net::implements::transport_error::tls_failure);
#endif
    }
}
