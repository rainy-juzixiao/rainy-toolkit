/*
 * Copyright 2026 rainy-juzixiao
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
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
