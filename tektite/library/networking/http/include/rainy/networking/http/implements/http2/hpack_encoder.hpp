#ifndef RAINY_NETWORKING_HTTP_HTTP2_HPACK_ENCODER_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_HPACK_ENCODER_HPP

#include <rainy/networking/http/implements/http2/hpack_static_table.hpp>

namespace rainy::networking::http::http2 {
    RAINY_TOOLKIT_API void hpack_encode_integer(core::text::string &output, std::size_t value, unsigned prefix, unsigned flags = 0);

    class RAINY_TOOLKIT_API hpack_encoder {
    public:
        void peer_table_size(std::size_t value) noexcept;
        core::text::string encode(const header_fields &fields);

    private:
        hpack_table table_;
        std::size_t minimum_{4096};
        std::size_t capacity_{4096};
        bool update_{false};
    };
}
#endif
