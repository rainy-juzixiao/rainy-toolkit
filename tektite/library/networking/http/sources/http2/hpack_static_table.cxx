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
#include <rainy/networking/http/implements/http2/hpack_static_table.hpp>

namespace rainy::networking::http::http2 {
    namespace {
        constexpr hpack_field static_table[] = {
            {":authority", ""},
            {":method", "GET"},
            {":method", "POST"},
            {":path", "/"},
            {":path", "/index.html"},
            {":scheme", "http"},
            {":scheme", "https"},
            {":status", "200"},
            {":status", "204"},
            {":status", "206"},
            {":status", "304"},
            {":status", "400"},
            {":status", "404"},
            {":status", "500"},
            {"accept-charset", ""},
            {"accept-encoding", "gzip, deflate"},
            {"accept-language", ""},
            {"accept-ranges", ""},
            {"accept", ""},
            {"access-control-allow-origin", ""},
            {"age", ""},
            {"allow", ""},
            {"authorization", ""},
            {"cache-control", ""},
            {"content-disposition", ""},
            {"content-encoding", ""},
            {"content-language", ""},
            {"content-length", ""},
            {"content-location", ""},
            {"content-range", ""},
            {"content-type", ""},
            {"cookie", ""},
            {"date", ""},
            {"etag", ""},
            {"expect", ""},
            {"expires", ""},
            {"from", ""},
            {"host", ""},
            {"if-match", ""},
            {"if-modified-since", ""},
            {"if-none-match", ""},
            {"if-range", ""},
            {"if-unmodified-since", ""},
            {"last-modified", ""},
            {"link", ""},
            {"location", ""},
            {"max-forwards", ""},
            {"proxy-authenticate", ""},
            {"proxy-authorization", ""},
            {"range", ""},
            {"referer", ""},
            {"refresh", ""},
            {"retry-after", ""},
            {"server", ""},
            {"set-cookie", ""},
            {"strict-transport-security", ""},
            {"transfer-encoding", ""},
            {"user-agent", ""},
            {"vary", ""},
            {"via", ""},
            {"www-authenticate", ""},
        };
        static_assert(std::size(static_table) == hpack_static_size);
    }

    const hpack_field *hpack_static_field(const std::size_t index) noexcept {
        return index != 0 && index <= hpack_static_size ? &static_table[index - 1] : nullptr;
    }

    hpack_field hpack_table::at(const std::size_t index) const noexcept {
        if (index <= hpack_static_size) {
            const auto *entry = hpack_static_field(index);
            return entry ? *entry : hpack_field{};
        }
        const auto offset = index - hpack_static_size;
        if (offset > entries_.size()) {
            return {};
        }
        const auto &[name, value] = entries_[entries_.size() - offset];
        return {name, value};
    }

    std::size_t hpack_table::size() const noexcept {
        return hpack_static_size + entries_.size();
    }

    std::size_t hpack_table::capacity() const noexcept {
        return capacity_;
    }

    void hpack_table::set_capacity(const std::size_t value) noexcept {
        capacity_ = value;
        evict(value);
    }

    void hpack_table::insert(header_field field) {
        if (capacity_ < 32 || field.name.size() > capacity_ - 32 || field.value.size() > capacity_ - 32 - field.name.size()) {
            evict(0);
            return;
        }
        const auto size = field.name.size() + field.value.size() + 32;
        evict(capacity_ - size);
        entries_.push_back(utility::move(field));
        bytes_ += size;
    }

    void hpack_table::evict(const std::size_t available) noexcept {
        while (bytes_ > available) {
            const auto &[name, value] = entries_.front();
            bytes_ -= name.size() + value.size() + 32;
            entries_.erase(entries_.begin());
        }
    }
}
