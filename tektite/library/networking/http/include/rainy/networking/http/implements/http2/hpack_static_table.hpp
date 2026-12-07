#ifndef RAINY_NETWORKING_HTTP_HTTP2_HPACK_STATIC_TABLE_HPP
#define RAINY_NETWORKING_HTTP_HTTP2_HPACK_STATIC_TABLE_HPP

#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/message.hpp>

namespace rainy::networking::http::http2 {
    struct hpack_field {
        core::text::string_view name;
        core::text::string_view value;
    };

    inline constexpr std::size_t hpack_static_size = 61;

    RAINY_TOOLKIT_API const hpack_field *hpack_static_field(std::size_t index) noexcept;

    class hpack_table {
    public:
        hpack_field at(std::size_t index) const noexcept;
        std::size_t size() const noexcept;
        std::size_t capacity() const noexcept;
        void set_capacity(std::size_t value) noexcept;
        void insert(header_field field);

    private:
        void evict(std::size_t available) noexcept;
        header_fields entries_;
        std::size_t bytes_{};
        std::size_t capacity_{4096};
    };
}

#endif
