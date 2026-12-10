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
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/networking/http/implements/http1/writer.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>

namespace rainy::networking::http::http1 {
    namespace {
        std::error_code write_text(connection &wire, core::text::string_view value) {
            std::error_code error;
            const auto count = foundation::io::write(wire, foundation::io::const_buffer{value.data(), value.size()}, error);
            return !error && count != value.size() ? std::make_error_code(std::errc::io_error) : error;
        }

        std::error_code write_chunk(connection &wire, core::text::string_view bytes) {
            char digits[2 * sizeof(std::size_t)];
            const auto encoded = core::text::to_chars(digits, digits + sizeof(digits), bytes.size(), 16);
            core::text::string chunk(digits, static_cast<std::size_t>(encoded.ptr - digits));
            chunk += "\r\n";
            chunk.append(bytes.data(), bytes.size());
            chunk += "\r\n";
            return write_text(wire, chunk);
        }
    }

    body_reader::body_reader(connection &wire, response_framing framing, std::size_t length, std::size_t limit) noexcept :
        wire_(wire), framing_(framing), remaining_(length), limit_(limit),
        done_(framing == response_framing::none || (framing == response_framing::content_length && length == 0)) {
    }

    std::error_code body_reader::next_chunk() {
        std::error_code error;
        if (chunk_started_ && wire_.input.body(wire_, 2, error) != "\r\n") {
            return error ? error : std::make_error_code(std::errc::invalid_argument);
        }
        chunk_started_ = true;
        const auto header = wire_.input.line(wire_, error);
        if (error || !parse_chunk_size(header, remaining_)) {
            return error ? error : std::make_error_code(std::errc::invalid_argument);
        }
        if (remaining_ != 0) {
            return {};
        }
        std::size_t trailers = 0;
        while (true) {
            const auto line = wire_.input.line(wire_, error);
            if (error || line.empty()) {
                done_ = !error;
                return error;
            }
            if (trailers > 65534 || line.size() > 65534 - trailers || !implements::valid_trailer(line)) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            trailers += line.size() + 2;
        }
    }

    std::error_code body_reader::next(core::text::string &bytes, const std::size_t maximum) {
        bytes.clear();
        if (!done_ && framing_ == response_framing::chunked && remaining_ == 0) {
            if (const auto error = next_chunk()) {
                return error;
            }
        }
        if (done_) {
            return {};
        }
        const bool delimited = framing_ != response_framing::close_delimited;
        const auto available = limit_ - total_;
        if (delimited && remaining_ > available) {
            return std::make_error_code(std::errc::message_size);
        }
        const auto count = delimited ? (core::algorithm::min)(maximum, remaining_)
                                     : (core::algorithm::min)(maximum, available == 0 ? 1 : available);
        std::error_code error;
        const auto received = wire_.input.read_some(wire_, bytes, count, error);
        if (error) {
            return error;
        }
        if (received > available) {
            return std::make_error_code(std::errc::message_size);
        }
        if (received == 0) {
            done_ = !delimited;
            return delimited ? std::make_error_code(std::errc::io_error) : std::error_code{};
        }
        total_ += received;
        if (delimited) {
            remaining_ -= received;
            done_ = framing_ == response_framing::content_length && remaining_ == 0;
        }
        return {};
    }

    std::error_code body_reader::consume(body_sink &sink) {
        core::text::string bytes;
        for (;;) {
            if (const auto error = next(bytes, implements::body_block_size); error || bytes.empty()) {
                return error;
            }
            if (const auto error = implements::push_body(sink, bytes)) {
                return error;
            }
        }
    }

    bool has_body_framing(const header_fields &headers) noexcept {
        for (const auto &[name, value]: headers) {
            if (implements::ascii_iequals(name, "Content-Length") || implements::ascii_iequals(name, "Transfer-Encoding")) {
                return true;
            }
        }
        return false;
    }

    std::error_code write_stream_body(connection &wire, body_source &source, bool chunked, std::size_t limit) {
        std::size_t total = 0;
        core::text::string bytes;
        while (true) {
            if (const auto error = implements::pull_body(source, bytes, implements::body_block_size)) {
                return error;
            }
            if (bytes.empty()) {
                return chunked ? write_text(wire, "0\r\n\r\n") : std::error_code{};
            }
            if (limit && bytes.size() > limit - total) {
                return std::make_error_code(std::errc::message_size);
            }
            if (limit) {
                total += bytes.size();
            }
            if (const auto error = chunked ? write_chunk(wire, bytes) : write_text(wire, bytes)) {
                return error;
            }
        }
    }
}
