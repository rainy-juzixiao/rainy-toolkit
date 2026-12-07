#include <rainy/networking/http/implements/http1/connection.hpp>

namespace rainy::networking::http::http1 {
    namespace ssl = foundation::io::net::ssl;

    io_count write_wire(connection &stream, const core::text::string &wire, std::error_code &error) {
        return foundation::io::write(stream, foundation::io::const_buffer{wire.data(), wire.size()}, error);
    }

    std::error_code listener::bind(const address &requested, address &bound) {
        transport::transport_address actual;
        const auto error = deadline_listener::bind({requested.host, requested.port}, actual);
        if (!error) {
            bound = {utility::move(actual.host), actual.port};
        }
        return error;
    }

    core::memory::nebula_ptr<connection> listener::accept(const core::concurrency::atomic<bool> &stop, deadline limit,
                                                          std::error_code &error) {
        auto stream = core::memory::make_nebula<connection>();
        error = deadline_listener::accept(*stream, stop, limit);
        return error ? core::memory::nebula_ptr<connection>{} : utility::move(stream);
    }

    std::error_code configure_tls(ssl::context &context, const client_tls_options &options) {
#if RAINY_HAS_OPENSSL
        context.set_alpn_protos({"http/1.1"});
        context.set_verify_mode(options.verify_peer ? ssl::verify_mode::peer : ssl::verify_mode::none);
        if (options.verify_peer) {
            if (auto error = transport::load_tls_trust(context, options.ca_file)) {
                return error;
            }
        }
        return transport::load_tls_identity(context, options.client_certificate_file, options.client_private_key_file, false);
#else
        static_cast<void>(context);
        static_cast<void>(options);
        return make_error_code(transport_error::tls_failure);
#endif
    }

    std::error_code configure_tls(ssl::context &context, const server_tls_options &options) {
#if RAINY_HAS_OPENSSL
        context.set_alpn_protos({"http/1.1"});
        if (options.require_client_certificate) {
            context.set_verify_mode(ssl::verify_mode::peer | ssl::verify_mode::fail_if_no_peer_cert);
            if (auto error = transport::load_tls_trust(context, options.ca_file)) {
                return error;
            }
        }
        return transport::load_tls_identity(context, options.certificate_chain_file, options.private_key_file, true);
#else
        static_cast<void>(context);
        static_cast<void>(options);
        return make_error_code(transport_error::tls_failure);
#endif
    }
}
