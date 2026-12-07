#ifndef RAINY_NETWORKING_HTTP_BACKEND_HPP
#define RAINY_NETWORKING_HTTP_BACKEND_HPP

#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/server.hpp>

namespace rainy::networking::http::implements {
    using deadline = std::chrono::steady_clock::time_point;
    using request_dispatch = functional::move_only_delegate<response(request &)>;

    class client_backend {
    public:
        virtual ~client_backend() = default;
        virtual result send(const request &message, deadline limit) = 0;
        virtual void close_idle() noexcept = 0;
        virtual http_version negotiated_version() const noexcept = 0;
    };

    class server_backend {
    public:
        virtual ~server_backend() = default;
        virtual std::error_code bind(const address &endpoint) = 0;
        virtual address local_address() const noexcept = 0;
        virtual std::error_code serve(request_dispatch dispatch) = 0;
        virtual void stop() noexcept = 0;
    };

    class protocol_factory {
    public:
        virtual ~protocol_factory() = default;
        virtual core::memory::nebula_ptr<client_backend> make_client(const core::text::string &scheme, const core::text::string &host,
                                                                     std::uint16_t port, const client_options &options,
                                                                     std::error_code &error) = 0;
        virtual core::memory::nebula_ptr<server_backend> make_server(const server_options &options, std::error_code &error) = 0;
    };
    protocol_factory &protocols() noexcept;
}
#endif
