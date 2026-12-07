#ifndef RAINY_NETWORKING_HTTP_HTTP2_CONNECTION_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_CONNECTION_HPP

#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/foundation/io/network/implements/deadline_stream.hpp>
#include <rainy/networking/http/implements/backend.hpp>
#include <rainy/networking/http/implements/http2/stream.hpp>

namespace rainy::networking::http::http2 {
    class connection {
    public:
        connection(bool client, std::size_t header_limit, std::size_t body_limit, std::chrono::milliseconds request_timeout,
                   bool preface_received = false);
        ~connection();
        connection(const connection &) = delete;
        connection &operator=(const connection &) = delete;

        result send(const request &message, implements::deadline limit);
        bool can_accept() const noexcept;
        bool close_if_idle();
        bool closed() const noexcept;
        void stop() noexcept;
        void run(foundation::io::net::implements::deadline_stream &wire, const core::concurrency::atomic<bool> *shutdown = nullptr,
                 std::chrono::milliseconds grace = std::chrono::milliseconds{0}) noexcept;
        void dispatch(implements::request_dispatch &handler);
        bool dispatch_finished() const noexcept;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
    };

    core::memory::nebula_ptr<implements::client_backend> make_client_backend(client_options options);
    core::memory::nebula_ptr<implements::server_backend> make_server_backend(server_options options, std::error_code &error);
}
#endif
