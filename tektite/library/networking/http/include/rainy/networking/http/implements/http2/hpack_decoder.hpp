#ifndef RAINY_NETWORKING_HTTP_HTTP2_HPACK_DECODER_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_HPACK_DECODER_HPP

#include <rainy/networking/http/implements/http2/hpack_static_table.hpp>

namespace rainy::networking::http::http2 {
    RAINY_TOOLKIT_API bool hpack_decode_integer(core::text::string_view &input, unsigned prefix, std::size_t &value) noexcept;

    enum class hpack_result {
        success,
        compression_error,
        header_list_too_large
    };

    class RAINY_TOOLKIT_API hpack_decoder {
    public:
        void table_size_limit(std::size_t value) noexcept;
        hpack_result decode(core::text::string_view encoded, header_fields &fields, std::size_t limit);

    private:
        hpack_table table_;
        std::size_t allowed_capacity_{4096};
    };
}
#endif
