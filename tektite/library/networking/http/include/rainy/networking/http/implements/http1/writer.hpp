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
#ifndef RAINY_NETWORKING_HTTP_HTTP1_WRITER_HPP
#define RAINY_NETWORKING_HTTP_HTTP1_WRITER_HPP

#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>

namespace rainy::networking::http::http1 {
    class body_reader {
    public:
        body_reader(connection &wire, response_framing framing, std::size_t length, std::size_t limit) noexcept;
        std::error_code next(core::text::string &bytes, std::size_t maximum);
        std::error_code consume(body_sink &sink);
        std::size_t total() const noexcept { return total_; }
        bool done() const noexcept { return done_; }

    private:
        std::error_code next_chunk();
        connection &wire_;
        response_framing framing_;
        std::size_t remaining_;
        std::size_t limit_;
        std::size_t total_{};
        bool chunk_started_{false};
        bool done_{false};
    };

    bool has_body_framing(const header_fields &headers) noexcept;
    std::error_code write_stream_body(connection &wire, body_source &source, bool chunked, std::size_t limit);
}
#endif
