#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/backend.hpp>

namespace rainy::networking::http {
    struct client::state {
        client_options options;
        core::text::string base_url;
        core::memory::nebula_ptr<implements::client_backend> backend;
    };

    client::client() : client(client_options{}) {
    }

    client::client(client_options options) : client({}, utility::move(options)) {
    }

    client::client(core::text::string_view base_url, client_options options) :
        state_(new state{utility::move(options), core::text::string(base_url), {}}) {
    }

    client::~client() = default;
    client::client(client &&right) noexcept = default;
    client &client::operator=(client &&right) noexcept = default;

    namespace {
        request make_request(core::text::string_view method, request_target target, const header_fields &headers,
                             core::text::string_view body = {}, core::text::string_view content_type = {}) {
            auto fields = headers;
            if (!content_type.empty()) {
                fields.push_back({"Content-Type", core::text::string(content_type)});
            }
            request message(method, utility::move(target));
            message.headers(utility::move(fields)).body(body);
            return message;
        }

        result send_url(client &agent, core::text::string_view method, core::text::string_view url, const header_fields &headers,
                        core::text::string_view body = {}, core::text::string_view content_type = {}) {
            std::error_code error;
            auto target = parse_url(url, error);
            if (error) {
                return error;
            }
            return agent.send(make_request(method, utility::move(target), headers, body, content_type));
        }
    }

    result client::get(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "GET", url, headers);
    }

    result client::head(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "HEAD", url, headers);
    }

    result client::post(core::text::string_view url, core::text::string_view body, core::text::string_view content_type,
                        const header_fields &headers) {
        return send_url(*this, "POST", url, headers, body, content_type);
    }

    result client::put(core::text::string_view url, core::text::string_view body, core::text::string_view content_type,
                       const header_fields &headers) {
        return send_url(*this, "PUT", url, headers, body, content_type);
    }

    result client::patch(core::text::string_view url, core::text::string_view body, core::text::string_view content_type,
                         const header_fields &headers) {
        return send_url(*this, "PATCH", url, headers, body, content_type);
    }

    result client::delete_(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "DELETE", url, headers);
    }

    result client::options(core::text::string_view url, const header_fields &headers) {
        return send_url(*this, "OPTIONS", url, headers);
    }

    result client::send(const request &message) {
        if (!state_ || !state_->backend) {
            return std::make_error_code(std::errc::protocol_not_supported);
        }
        return state_->backend->send(message, std::chrono::steady_clock::now() + state_->options.timeout);
    }

    void client::close_idle_connections() noexcept {
        if (state_ && state_->backend) {
            state_->backend->close_idle();
        }
    }
}
