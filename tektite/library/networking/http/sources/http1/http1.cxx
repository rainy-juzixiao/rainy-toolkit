#include <rainy/networking/http/implements/http1/core.hpp>
#include <rainy/foundation/io/buffer.hpp>

namespace rainy::networking::http::http1 {
    std::size_t write_wire(http1::tcp_stream &stream, const core::text::string &wire, std::error_code &error) {
        const auto written = foundation::io::write(stream, foundation::io::const_buffer{wire.data(), wire.size()}, error);
        if (!error && written != wire.size()) {
            error = std::make_error_code(std::errc::io_error);
        }
        return written;
    }

    std::size_t write_wire(http1::tls_stream &stream, const core::text::string &wire, std::error_code &error) {
        const auto written = foundation::io::write(stream, foundation::io::const_buffer{wire.data(), wire.size()}, error);
        if (!error && written != wire.size()) {
            error = std::make_error_code(std::errc::io_error);
        }
        return written;
    }
    std::size_t write_request(tcp_stream &stream, const request &message, std::error_code &error) {
        const auto wire = encode_request(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }

    std::size_t write_request(tls_stream &stream, const request &message, std::error_code &error) {
        const auto wire = encode_request(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }

    std::size_t write_response(tcp_stream &stream, const response &message, std::error_code &error) {
        const auto wire = encode_response(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }

    std::size_t write_response(tls_stream &stream, const response &message, std::error_code &error) {
        const auto wire = encode_response(message, error);
        return error ? 0 : write_wire(stream, wire, error);
    }
}
