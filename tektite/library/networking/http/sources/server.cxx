#include <rainy/networking/http/server.hpp>
#include <rainy/networking/http/implements/backend.hpp>

namespace rainy::networking::http {
    struct server::state {
        struct route_entry {
            core::text::string method;
            core::text::string pattern;
            handler_type handler;
        };
        server_options options;
        core::collections::vector<route_entry> routes;
        core::memory::nebula_ptr<implements::server_backend> backend;
    };

    server::server(server_options options) : state_(new state{utility::move(options), {}, {}}) {
    }

    server::~server() = default;
    server::server(server &&right) noexcept = default;
    server &server::operator=(server &&right) noexcept = default;

    server &server::route(core::text::string_view method, core::text::string_view pattern, handler_type handler) {
        if (state_) {
            state_->routes.push_back({core::text::string(method), core::text::string(pattern), utility::move(handler)});
        }
        return *this;
    }

    server &server::get(core::text::string_view pattern, handler_type handler) {
        return route("GET", pattern, utility::move(handler));
    }

    server &server::head(core::text::string_view pattern, handler_type handler) {
        return route("HEAD", pattern, utility::move(handler));
    }

    server &server::post(core::text::string_view pattern, handler_type handler) {
        return route("POST", pattern, utility::move(handler));
    }

    server &server::put(core::text::string_view pattern, handler_type handler) {
        return route("PUT", pattern, utility::move(handler));
    }

    server &server::patch(core::text::string_view pattern, handler_type handler) {
        return route("PATCH", pattern, utility::move(handler));
    }

    server &server::delete_(core::text::string_view pattern, handler_type handler) {
        return route("DELETE", pattern, utility::move(handler));
    }

    server &server::options(core::text::string_view pattern, handler_type handler) {
        return route("OPTIONS", pattern, utility::move(handler));
    }

    std::error_code server::listen_and_serve(const address &endpoint) {
        const auto error = bind(endpoint);
        return error ? error : serve();
    }

    std::error_code server::bind(const address &endpoint) {
        if (!state_ || !state_->backend) {
            return std::make_error_code(std::errc::protocol_not_supported);
        }
        return state_->backend->bind(endpoint);
    }

    address server::local_address() const noexcept {
        return state_ && state_->backend ? state_->backend->local_address() : address{};
    }

    std::error_code server::serve() {
        return std::make_error_code(std::errc::protocol_not_supported);
    }

    void server::stop() noexcept {
        if (state_ && state_->backend) {
            state_->backend->stop();
        }
    }
}
