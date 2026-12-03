#include <rainy/networking/http/http1/session.hpp>

namespace rainy::networking::http::implements {
    void close_stream(http1::tcp_stream &stream) noexcept {
        std::error_code error;
        stream.close(error);
    }

    void close_stream(http1::tls_stream &stream) noexcept {
        std::error_code error;
        stream.shutdown(error);
        stream.next_layer().close(error);
    }

    void reject_request(http1::tcp_stream &stream, const http_code status, const http_version version) {
        response rejection{status, version};
        rejection.headers({header_field{.name = "Connection", .value = "close"}});
        std::error_code ignored;
        http1::write_response(stream, rejection, ignored);
        close_stream(stream);
    }

    void reject_request(http1::tls_stream &stream, const http_code status, const http_version version) {
        response rejection{status, version};
        rejection.headers({header_field{.name = "Connection", .value = "close"}});
        std::error_code ignored;
        http1::write_response(stream, rejection, ignored);
        close_stream(stream);
    }
}

namespace rainy::networking::http::http1 {
    client::client(tcp_stream &stream) noexcept : tcp_{&stream} {
    }

    client::client(tls_stream &stream) noexcept : tls_{&stream} {
    }

    response client::exchange(const request &message, std::error_code &error) {
        if (unavailable_) {
            error = std::make_error_code(std::errc::not_connected);
            return {};
        }
        if (tcp_) {
            write_request(*tcp_, message, error);
        } else {
            write_request(*tls_, message, error);
        }
        if (error) {
            return {};
        }
        response result;
        for (;;) {
            const auto head = tcp_ ? reader_.head(*tcp_, error, message.method() == "CONNECT")
                                   : reader_.head(*tls_, error, message.method() == "CONNECT");
            if (error) {
                unavailable_ = true;
                tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
                return {};
            }
            std::size_t length{};
            response_framing framing{};
            if (!parse_response_head({head.data(), head.size()}, result, length, framing,
                                                 {message.method().data(), message.method().size()}, error)) {
                unavailable_ = true;
                tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
                return {};
            }
            if (result.status() == http_code::switching_protocols) {
                error = std::make_error_code(std::errc::protocol_not_supported);
                unavailable_ = true;
                tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
                return {};
            }
            if (static_cast<unsigned int>(result.status()) >= 200) {
                if (framing == response_framing::tunnel) {
                    unavailable_ = true;
                    return result;
                }
                core::text::string body;
                if (framing == response_framing::chunked) {
                    body = tcp_ ? reader_.chunked_body(*tcp_, error) : reader_.chunked_body(*tls_, error);
                } else if (framing == response_framing::close_delimited) {
                    body = tcp_ ? reader_.until_eof(*tcp_, error) : reader_.until_eof(*tls_, error);
                } else if (framing == response_framing::content_length) {
                    body = tcp_ ? reader_.body(*tcp_, length, error) : reader_.body(*tls_, length, error);
                }
                if (error) {
                    unavailable_ = true;
                    tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
                    return {};
                }
                result.body({body.data(), body.size()});
                if (framing == response_framing::chunked) {
                    auto headers = result.headers();
                    implements::decoded_chunked_headers(headers, body.size());
                    result.headers(utility::move(headers));
                }
                const bool close_requested = implements::has_connection_option(message.headers(), "close") ||
                                             implements::has_connection_option(result.headers(), "close");
                const bool http_1_0_without_keep_alive =
                    (message.version() == http_version::http_1_0 || result.version() == http_version::http_1_0) &&
                    (!implements::has_connection_option(message.headers(), "keep-alive") ||
                     !implements::has_connection_option(result.headers(), "keep-alive"));
                if (framing == response_framing::close_delimited || close_requested || http_1_0_without_keep_alive) {
                    unavailable_ = true;
                    tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
                }
                return result;
            }
        }
    }

    server::server(tcp_stream &stream) noexcept : tcp_{&stream} {
    }

    server::server(tls_stream &stream) noexcept : tls_{&stream} {
    }

    request server::receive(std::error_code &error) {
        if (unavailable_) {
            error = std::make_error_code(std::errc::not_connected);
            return {};
        }
        if (received_) {
            error = std::make_error_code(std::errc::operation_in_progress);
            return {};
        }
        const auto head = tcp_ ? reader_.head(*tcp_, error) : reader_.head(*tls_, error);
        if (error) {
            if (error == std::make_error_code(std::errc::message_size)) {
                tcp_ ? implements::reject_request(*tcp_, http_code::request_header_fields_too_large, http_version::http_1_1)
                     : implements::reject_request(*tls_, http_code::request_header_fields_too_large, http_version::http_1_1);
            } else {
                tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
            }
            unavailable_ = true;
            return {};
        }
        request result;
        std::size_t length{};
        bool chunked{};
        if (!parse_request_head({head.data(), head.size()}, result, length, chunked, error)) {
            const auto status =
                error == std::make_error_code(std::errc::protocol_not_supported) ? http_code::not_implemented : http_code::bad_request;
            tcp_ ? implements::reject_request(*tcp_, status, http_version::http_1_1)
                 : implements::reject_request(*tls_, status, http_version::http_1_1);
            unavailable_ = true;
            return {};
        }
        const auto body = chunked ? (tcp_ ? reader_.chunked_body(*tcp_, error) : reader_.chunked_body(*tls_, error))
                                  : (tcp_ ? reader_.body(*tcp_, length, error) : reader_.body(*tls_, length, error));
        if (error) {
            tcp_ ? implements::reject_request(*tcp_, http_code::bad_request, result.version())
                 : implements::reject_request(*tls_, http_code::bad_request, result.version());
            unavailable_ = true;
            return {};
        }
        result.body({body.data(), body.size()});
        if (chunked) {
            auto headers = result.headers();
            implements::decoded_chunked_headers(headers, body.size());
            result.headers(utility::move(headers));
        }
        auto target = result.target();
        if (target.form() != request_target_form::absolute) {
            target.scheme(tls_ ? "https" : "http");
        }
        result.target(utility::move(target));
        request_method_ = result.method();
        request_version_ = result.version();
        received_ = true;
        close_after_response_ =
            implements::has_connection_option(result.headers(), "close") ||
            (request_version_ == http_version::http_1_0 && !implements::has_connection_option(result.headers(), "keep-alive"));
        return result;
    }

    std::size_t server::send(const response &message, std::error_code &error) {
        if (unavailable_ || !received_) {
            error = std::make_error_code(std::errc::not_connected);
            return 0;
        }
        response outgoing = message;
        if (request_version_ == http_version::http_1_0) {
            outgoing.version(http_version::http_1_0);
        }
        if (close_after_response_ && !implements::has_connection_option(outgoing.headers(), "close")) {
            auto headers = outgoing.headers();
            headers.push_back(header_field{.name = "Connection", .value = "close"});
            outgoing.headers(utility::move(headers));
        }
        auto wire = encode_response(outgoing, {request_method_.data(), request_method_.size()}, error);
        if (error) {
            return 0;
        }
        const auto written = tcp_ ? write_wire(*tcp_, wire, error) : write_wire(*tls_, wire, error);
        if (error) {
            unavailable_ = true;
            tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
            return written;
        }
        if (static_cast<unsigned int>(outgoing.status()) >= 200) {
            received_ = false;
            if (request_method_ == "CONNECT" && static_cast<unsigned int>(outgoing.status()) < 300) {
                unavailable_ = true;
                return written;
            }
            if (close_after_response_ || implements::has_connection_option(outgoing.headers(), "close")) {
                unavailable_ = true;
                tcp_ ? implements::close_stream(*tcp_) : implements::close_stream(*tls_);
            }
        }
        return written;
    }
}
