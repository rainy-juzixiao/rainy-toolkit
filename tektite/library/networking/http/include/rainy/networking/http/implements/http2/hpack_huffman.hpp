#ifndef RAINY_NETWORKING_HTTP_HTTP2_HPACK_HUFFMAN_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_HPACK_HUFFMAN_HPP

#include <cstdint>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>

namespace rainy::networking::http::http2 {
    RAINY_TOOLKIT_API core::text::string hpack_huffman_encode(core::text::string_view input);
    RAINY_TOOLKIT_API bool hpack_huffman_decode(core::text::string_view input, core::text::string &output, std::size_t limit);
}

#endif
