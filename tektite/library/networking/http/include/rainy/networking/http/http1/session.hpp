#ifndef RAINY_NETWORKING_HTTP_HTTP1_SESSION_HPP
#define RAINY_NETWORKING_HTTP_HTTP1_SESSION_HPP
#include <rainy/networking/http/http1/core.hpp>

namespace rainy::networking::http::http1 {
    class RAINY_TOOLKIT_API client {
    public:
        explicit client(tcp_stream &stream) noexcept;
        explicit client(tls_stream &stream) noexcept;

        response exchange(const request &message, std::error_code &error);

    private:
        tcp_stream *tcp_{};
        tls_stream *tls_{};
        reader reader_;
        bool unavailable_{};
    };

    class RAINY_TOOLKIT_API server {
    public:
        explicit server(tcp_stream &stream) noexcept;
        explicit server(tls_stream &stream) noexcept;

        request receive(std::error_code &error);
        std::size_t send(const response &message, std::error_code &error);

    private:
        tcp_stream *tcp_{};
        tls_stream *tls_{};
        reader reader_;
        core::text::string request_method_;
        http_version request_version_{http_version::http_1_1};
        bool received_{};
        bool close_after_response_{};
        bool unavailable_{};
    };
}
#endif
