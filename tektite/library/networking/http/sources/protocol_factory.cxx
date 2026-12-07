#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>

namespace rainy::networking::http::implements {
    namespace {
        class default_protocol_factory final : public protocol_factory {
        public:
            core::memory::nebula_ptr<client_backend> make_client(const core::text::string &, const core::text::string &, std::uint16_t,
                                                                 const client_options &options, std::error_code &error) override {
                error.clear();
                switch (options.protocol) {
                    case protocol_policy::http_1_1_only:
                        return http1::make_client_backend(options);
                    case protocol_policy::http_2_only:
                    case protocol_policy::automatic:
                        return http2::make_client_backend(options);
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
                }
                error = std::make_error_code(std::errc::protocol_not_supported);
                return {};
            }
        };
    }

    protocol_factory &protocols() noexcept {
        static default_protocol_factory factory;
        return factory;
    }
}
