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
#ifndef RAINY_NETWORKING_HTTP_IMPLEMENTS_BODY_HPP
#define RAINY_NETWORKING_HTTP_IMPLEMENTS_BODY_HPP

#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/result.hpp>

namespace rainy::networking::http::implements {
    inline constexpr std::size_t body_block_size = 16384;

    // A peer can announce an arbitrarily large body and never send it. Cap speculative storage,
    // then grow only as bytes arrive. The decoder enforces the wire or decoded limit independently.
    inline rain_fn reserve_body_hint(core::text::string &body, std::size_t length, std::size_t limit) -> void {
        constexpr std::size_t max_hint = 1024u * 1024u;
        if (length && length <= limit) {
            body.reserve(length < max_hint ? length : max_hint);
        }
    }

    inline rain_fn append_body(core::text::string &body, core::text::string_view chunk, std::size_t limit) -> std::error_code {
        const auto bound = limit < body.max_size() ? limit : body.max_size();
        if (body.size() > bound || chunk.size() > bound - body.size()) {
            return std::make_error_code(std::errc::message_size);
        }
        if (chunk.empty()) {
            return {};
        }
        const auto needed = body.size() + chunk.size();
        const auto capacity = body.capacity();
        if (needed > capacity) {
            const auto grown = capacity > bound / 2 ? bound : capacity * 2;
            body.reserve(grown < needed ? needed : grown);
        }
        body.append(chunk.data(), chunk.size());
        return {};
    }

    std::error_code pull_body(body_source &source, core::text::string &buffer, std::size_t maximum) noexcept;
    std::error_code push_body(body_sink &sink, core::text::string_view bytes) noexcept;

    struct body_stream {
        explicit body_stream(body_source source, bool inbound = false) : next(utility::move(source)), incoming(inbound) {
        }
        mutable foundation::concurrency::mutex mutex;
        body_source next;
        const bool incoming;
        const request *consumer{};
        bool consuming{false};
        std::error_code error;
    };

    struct body_access {
        static bool upload(const request &value) noexcept;
        static body_source take(const request &value);
        static body_source take(const response &value);
        static RAINY_TOOLKIT_API rain_fn attach(request &value, body_source source) -> core::memory::shared_ptr<body_stream>;
        static std::error_code consume(const core::memory::shared_ptr<body_stream> &state, const request *owner, body_sink &sink);
        static void expire(const core::memory::shared_ptr<body_stream> &state) noexcept;
        static std::error_code error(const core::memory::shared_ptr<body_stream> &state) noexcept;
    };

    using select_body_sink = functional::move_only_delegate<body_sink *(const response &)>;
}
#endif
