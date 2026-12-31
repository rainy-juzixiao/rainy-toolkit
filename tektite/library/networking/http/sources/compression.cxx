/*
 * Copyright 2027 rainy-juzixiao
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
#include <rainy/networking/http/implements/compression.hpp>

#if RAINY_HAS_COMPRESSION
#include <limits>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <rainy/networking/http/server.hpp>
#include <zlib.h>

namespace rainy::networking::http::implements {
    namespace {
        constexpr std::size_t compression_buffer_size = 16384;

        rain_fn zlib_error(const int code) noexcept -> std::error_code {
            switch (code) {
                case Z_MEM_ERROR:
                    return std::make_error_code(std::errc::not_enough_memory);
                case Z_DATA_ERROR:
                case Z_NEED_DICT:
                case Z_BUF_ERROR:
                    return std::make_error_code(std::errc::illegal_byte_sequence);
                default:
                    return std::make_error_code(std::errc::protocol_error);
            }
        }

        rain_fn trim_ows(const core::text::string_view value) noexcept -> core::text::string_view {
            std::size_t first = 0;
            std::size_t last = value.size();
            while (first < last && (value[first] == ' ' || value[first] == '\t')) {
                ++first;
            }
            while (last > first && (value[last - 1] == ' ' || value[last - 1] == '\t')) {
                --last;
            }
            return value.substr(first, last - first);
        }

        rain_fn parse_quality(const core::text::string_view value, int &quality) noexcept -> bool {
            const auto text = trim_ows(value);
            if (text.empty()) {
                return false;
            }
            std::size_t index = 0;
            int whole = 0;
            if (text[index] == '0') {
                whole = 0;
                ++index;
            } else if (text[index] == '1') {
                whole = 1000;
                ++index;
            } else {
                return false;
            }
            int fraction = 0;
            if (index < text.size() && text[index] == '.') {
                ++index;
                int digits = 0;
                while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
                    if (++digits > 3) {
                        return false;
                    }
                    fraction = fraction * 10 + (text[index] - '0');
                    ++index;
                }
                while (digits < 3) {
                    fraction *= 10;
                    ++digits;
                }
            }
            if (index != text.size() || (whole == 1000 && fraction != 0)) {
                return false;
            }
            quality = whole + fraction;
            return true;
        }

        rain_fn parse_coding_entry(core::text::string_view entry, core::text::string_view &coding, int &quality) noexcept -> bool {
            entry = trim_ows(entry);
            if (entry.empty()) {
                return false;
            }
            const auto separator = entry.find(';');
            coding = trim_ows(entry.substr(0, separator));
            if (coding.empty()) {
                return false;
            }
            quality = 1000;
            if (separator == core::text::string_view::npos) {
                return true;
            }
            auto parameters = entry.substr(separator + 1);
            bool seen_quality = false;
            for (;;) {
                const auto semicolon = parameters.find(';');
                const auto parameter = trim_ows(parameters.substr(0, semicolon));
                if (!parameter.empty()) {
                    const auto equals = parameter.find('=');
                    if (equals != core::text::string_view::npos) {
                        const auto name = trim_ows(parameter.substr(0, equals));
                        if (ascii_iequals(name, "q")) {
                            int parsed = 0;
                            if (seen_quality || !parse_quality(parameter.substr(equals + 1), parsed)) {
                                quality = 0;
                                return true;
                            }
                            seen_quality = true;
                            quality = parsed;
                        }
                    }
                }
                if (semicolon == core::text::string_view::npos) {
                    break;
                }
                parameters = parameters.substr(semicolon + 1);
            }
            return true;
        }

        rain_fn field_tokens_contain(const core::text::string_view value, const core::text::string_view wanted) noexcept -> bool {
            auto remaining = value;
            for (;;) {
                const auto comma = remaining.find(',');
                const auto token = trim_ows(remaining.substr(0, comma));
                if (ascii_iequals(token, wanted)) {
                    return true;
                }
                if (comma == core::text::string_view::npos) {
                    return false;
                }
                remaining = remaining.substr(comma + 1);
            }
        }

        rain_fn has_field(const header_fields &headers, const core::text::string_view wanted) noexcept -> bool {
            for (const auto &field: headers) {
                if (ascii_iequals(field.name, wanted)) {
                    return true;
                }
            }
            return false;
        }

        rain_fn header_value(const header_fields &headers, const core::text::string_view wanted) -> core::text::string_view {
            for (const auto &field: headers) {
                if (ascii_iequals(field.name, wanted)) {
                    return {field.value.data(), field.value.size()};
                }
            }
            return {};
        }

        rain_fn is_event_stream(const header_fields &headers) -> bool {
            const auto value = header_value(headers, "Content-Type");
            const auto separator = value.find(';');
            return ascii_iequals(trim_ows(value.substr(0, separator)), "text/event-stream");
        }

        rain_fn has_content_encoding(const response &reply) noexcept -> bool {
            return has_field(reply.headers(), "Content-Encoding");
        }

        rain_fn is_gzip_coding(const core::text::string_view coding) noexcept -> bool {
            return ascii_iequals(coding, "gzip") || ascii_iequals(coding, "x-gzip");
        }

        rain_fn coding_matches(const core::text::string_view actual, const core::text::string_view wanted) noexcept -> bool {
            if (is_gzip_coding(wanted)) {
                return is_gzip_coding(actual);
            }
            return ascii_iequals(actual, wanted);
        }

        struct scanned_coding_quality {
            bool present{false};
            int explicit_quality{-1};
            int wildcard_quality{-1};
        };

        rain_fn scan_coding_quality(const header_fields &headers, const core::text::string_view wanted) -> scanned_coding_quality {
            scanned_coding_quality result;
            for (const auto &field: headers) {
                if (!ascii_iequals(field.name, "Accept-Encoding")) {
                    continue;
                }
                result.present = true;
                auto remaining = core::text::string_view{field.value.data(), field.value.size()};
                for (;;) {
                    const auto comma = remaining.find(',');
                    const auto entry = remaining.substr(0, comma);
                    auto coding = core::text::string_view{};
                    int quality = 1000;
                    if (parse_coding_entry(entry, coding, quality)) {
                        if (coding == "*") {
                            if (quality > result.wildcard_quality) {
                                result.wildcard_quality = quality;
                            }
                        } else if (coding_matches(coding, wanted) && quality > result.explicit_quality) {
                            result.explicit_quality = quality;
                        }
                    }
                    if (comma == core::text::string_view::npos) {
                        break;
                    }
                    remaining = remaining.substr(comma + 1);
                }
            }
            return result;
        }

        rain_fn accepts_content_coding(const header_fields &headers, const core::text::string_view wanted) -> bool {
            const auto scanned = scan_coding_quality(headers, wanted);
            if (!scanned.present) {
                return true;
            }
            if (scanned.explicit_quality >= 0) {
                return scanned.explicit_quality > 0;
            }
            if (scanned.wildcard_quality >= 0) {
                return scanned.wildcard_quality > 0;
            }
            return ascii_iequals(wanted, "identity");
        }

        rain_fn response_representation_acceptable(const header_fields &request_headers, const header_fields &response_headers)
            -> bool {
            bool has_coding = false;
            for (const auto &field: response_headers) {
                if (!ascii_iequals(field.name, "Content-Encoding")) {
                    continue;
                }
                auto remaining = core::text::string_view{field.value.data(), field.value.size()};
                for (;;) {
                    const auto comma = remaining.find(',');
                    const auto coding = trim_ows(remaining.substr(0, comma));
                    if (!coding.empty()) {
                        has_coding = true;
                        if (!accepts_content_coding(request_headers, coding)) {
                            return false;
                        }
                    }
                    if (comma == core::text::string_view::npos) {
                        break;
                    }
                    remaining = remaining.substr(comma + 1);
                }
            }
            return has_coding || accepts_content_coding(request_headers, "identity");
        }

        rain_fn add_vary_accept_encoding(response &reply) -> void {
            for (const auto &field: reply.headers()) {
                if (ascii_iequals(field.name, "Vary") &&
                    (field_tokens_contain({field.value.data(), field.value.size()}, "Accept-Encoding") ||
                     field_tokens_contain({field.value.data(), field.value.size()}, "*"))) {
                    return;
                }
            }
            header_fields fields;
            bool merged = false;
            for (const auto &field: reply.headers()) {
                if (!merged && ascii_iequals(field.name, "Vary")) {
                    header_field replacement = field;
                    if (trim_ows({replacement.value.data(), replacement.value.size()}).empty()) {
                        replacement.value = "Accept-Encoding";
                    } else {
                        replacement.value += ", Accept-Encoding";
                    }
                    fields.push_back(utility::move(replacement));
                    merged = true;
                    continue;
                }
                fields.push_back(field);
            }
            if (!merged) {
                fields.push_back({"Vary", "Accept-Encoding"});
            }
            reply.headers(utility::move(fields));
        }

        rain_fn has_strong_etag(const header_fields &headers) -> bool {
            const auto tag = trim_ows(header_value(headers, "ETag"));
            if (tag.size() < 2 || tag[0] != '"' || tag[tag.size() - 1] != '"') {
                return false;
            }

            for (std::size_t index = 1; index < tag.size() - 1; ++index) {
                const auto byte = static_cast<unsigned char>(tag[index]);
                if (byte < 0x21 || byte == '"' || byte == 0x7f) {
                    return false;
                }
            }
            return true;
        }

        struct gzip_source_state {
            explicit gzip_source_state(body_source input_source, const std::size_t input_limit) :
                input(utility::move(input_source)), raw_limit(input_limit) {
                if (deflater.error()) {
                    error = deflater.error();
                }
            }

            rain_fn pull(core::text::string &output, const std::size_t maximum) -> std::error_code {
                output.clear();
                if (maximum == 0) {
                    return std::make_error_code(std::errc::invalid_argument);
                }
                if (error) {
                    return error;
                }
                if (pending.empty() && !finished) {
                    if (!input_done) {
                        core::text::string chunk;
                        if (const auto read_error = pull_body(input, chunk, body_block_size)) {
                            error = read_error;
                            return error;
                        }
                        if (!chunk.empty()) {
                            if (raw_limit && chunk.size() > raw_limit - raw_count) {
                                error = std::make_error_code(std::errc::message_size);
                                return error;
                            }
                            raw_count += chunk.size();
                        }
                        body_sink collect = [this](const core::text::string_view bytes) -> std::error_code {
                            pending.append(bytes.data(), bytes.size());
                            return {};
                        };
                        if (chunk.empty()) {
                            input_done = true;
                            if (const auto finish_error = deflater.finish(collect)) {
                                error = finish_error;
                                return error;
                            }
                            finished = true;
                        } else if (const auto write_error = deflater.write({chunk.data(), chunk.size()}, collect, true)) {
                            error = write_error;
                            return error;
                        }
                    }
                }
                if (pending.empty()) {
                    return {};
                }
                const auto count = maximum < pending.size() ? maximum : pending.size();
                output.append(pending.data(), count);
                pending.erase(0, count);
                return {};
            }

            body_source input;
            const std::size_t raw_limit;
            deflate_stream deflater{gzip_window_bits};
            core::text::string pending;
            std::size_t raw_count{0};
            bool input_done{false};
            bool finished{false};
            std::error_code error;
        };
    }

    struct deflate_stream::state {
        ~state() {
            if (initialized) {
                deflateEnd(&stream);
            }
        }

        z_stream stream{};
        bool initialized{false};
        bool finished{false};
    };

    deflate_stream::deflate_stream(const int window_bits) noexcept {
        try {
            state_ = core::memory::make_nebula<state>();
            const int result = deflateInit2(&state_->stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, window_bits, 8, Z_DEFAULT_STRATEGY);
            if (result != Z_OK) {
                error_ = zlib_error(result);
                state_.reset();
                return;
            }
            state_->initialized = true;
        } catch (...) {
            state_.reset();
            error_ = std::make_error_code(std::errc::not_enough_memory);
        }
    }

    deflate_stream::~deflate_stream() = default;

    deflate_stream::deflate_stream(deflate_stream &&right) noexcept = default;

    rain_fn deflate_stream::operator=(deflate_stream &&right) noexcept -> deflate_stream & = default;

    rain_fn deflate_stream::write(const core::text::string_view input, body_sink &sink, const bool sync) -> std::error_code {
        if (error_) {
            return error_;
        }
        if (!state_) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        if (state_->finished) {
            return std::make_error_code(std::errc::invalid_argument);
        }
        const auto maximum_piece = static_cast<std::size_t>((std::numeric_limits<uInt>::max)());
        std::size_t offset = 0;
        bool first = true;
        while (first || offset < input.size()) {
            first = false;
            const auto remaining = input.size() - offset;
            const auto count = remaining < maximum_piece ? remaining : maximum_piece;
            state_->stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data() + offset));
            state_->stream.avail_in = static_cast<uInt>(count);
            for (;;) {
                unsigned char output[compression_buffer_size];
                state_->stream.next_out = output;
                state_->stream.avail_out = static_cast<uInt>(sizeof(output));
                const int result = deflate(&state_->stream, sync ? Z_SYNC_FLUSH : Z_NO_FLUSH);
                const auto produced = sizeof(output) - state_->stream.avail_out;
                if (produced != 0) {
                    if (const auto sink_error = push_body(sink, {reinterpret_cast<const char *>(output), produced})) {
                        error_ = sink_error;
                        return error_;
                    }
                }
                if (result == Z_BUF_ERROR && produced == 0 && state_->stream.avail_in == 0) {
                    break;
                }
                if (result != Z_OK) {
                    error_ = zlib_error(result);
                    return error_;
                }
                if (state_->stream.avail_in != 0 || produced == sizeof(output)) {
                    continue;
                }
                break;
            }
            offset += count;
        }
        return {};
    }

    rain_fn deflate_stream::finish(body_sink &sink) -> std::error_code {
        if (error_) {
            return error_;
        }
        if (!state_) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        if (state_->finished) {
            return {};
        }
        state_->stream.next_in = nullptr;
        state_->stream.avail_in = 0;
        for (;;) {
            unsigned char output[compression_buffer_size];
            state_->stream.next_out = output;
            state_->stream.avail_out = static_cast<uInt>(sizeof(output));
            const int result = deflate(&state_->stream, Z_FINISH);
            const auto produced = sizeof(output) - state_->stream.avail_out;
            if (produced != 0) {
                if (const auto sink_error = push_body(sink, {reinterpret_cast<const char *>(output), produced})) {
                    error_ = sink_error;
                    return error_;
                }
            }
            if (result == Z_STREAM_END) {
                state_->finished = true;
                return {};
            }
            if (result != Z_OK) {
                error_ = zlib_error(result);
                return error_;
            }
        }
    }

    rain_fn deflate_stream::reset() -> std::error_code {
        if (!state_) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        const int result = deflateReset(&state_->stream);
        if (result != Z_OK) {
            error_ = zlib_error(result);
            return error_;
        }
        state_->finished = false;
        error_.clear();
        return {};
    }

    rain_fn deflate_stream::finished() const noexcept -> bool {
        return state_ && state_->finished;
    }

    rain_fn deflate_stream::ready() const noexcept -> bool {
        return state_ && !error_ && !state_->finished;
    }

    rain_fn deflate_stream::error() const noexcept -> std::error_code {
        return error_;
    }

    struct inflate_stream::state {
        ~state() {
            if (initialized) {
                inflateEnd(&stream);
            }
        }

        z_stream stream{};
        bool initialized{false};
        bool ended{false};
        std::size_t members{0};
    };

    inflate_stream::inflate_stream(const int window_bits) noexcept {
        try {
            state_ = core::memory::make_nebula<state>();
            const int result = inflateInit2(&state_->stream, window_bits);
            if (result != Z_OK) {
                error_ = zlib_error(result);
                state_.reset();
                return;
            }
            state_->initialized = true;
        } catch (...) {
            state_.reset();
            error_ = std::make_error_code(std::errc::not_enough_memory);
        }
    }

    inflate_stream::~inflate_stream() = default;

    inflate_stream::inflate_stream(inflate_stream &&right) noexcept = default;

    rain_fn inflate_stream::operator=(inflate_stream &&right) noexcept -> inflate_stream & = default;

    rain_fn inflate_stream::write(const core::text::string_view input, body_sink &sink, const std::size_t limit, std::size_t &total)
        -> std::error_code {
        if (error_) {
            return error_;
        }
        if (!state_) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        if (input.empty()) {
            return {};
        }
        const auto maximum_piece = static_cast<std::size_t>((std::numeric_limits<uInt>::max)());
        std::size_t offset = 0;
        while (offset < input.size()) {
            if (state_->ended) {
                const int reset_result = inflateReset(&state_->stream);
                if (reset_result != Z_OK) {
                    error_ = zlib_error(reset_result);
                    return error_;
                }
                state_->ended = false;
            }
            const auto remaining = input.size() - offset;
            const auto count = remaining < maximum_piece ? remaining : maximum_piece;
            state_->stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.data() + offset));
            state_->stream.avail_in = static_cast<uInt>(count);
            for (;;) {
                unsigned char output[compression_buffer_size];
                state_->stream.next_out = output;
                state_->stream.avail_out = static_cast<uInt>(sizeof(output));
                const int result = inflate(&state_->stream, Z_NO_FLUSH);
                const auto produced = sizeof(output) - state_->stream.avail_out;
                if (produced != 0) {
                    if (limit && produced > limit - total) {
                        error_ = std::make_error_code(std::errc::message_size);
                        return error_;
                    }
                    total += produced;
                    if (const auto sink_error = push_body(sink, {reinterpret_cast<const char *>(output), produced})) {
                        error_ = sink_error;
                        return error_;
                    }
                }
                if (result == Z_STREAM_END) {
                    state_->ended = true;
                    ++state_->members;
                    break;
                }
                if (result == Z_OK || result == Z_BUF_ERROR) {
                    if (state_->stream.avail_in == 0 && state_->stream.avail_out != 0) {
                        break;
                    }
                    if (result == Z_BUF_ERROR) {
                        if (produced == sizeof(output)) {
                            continue;
                        }
                        error_ = zlib_error(result);
                        return error_;
                    }
                    if (produced == 0 && state_->stream.avail_out != 0) {
                        error_ = std::make_error_code(std::errc::illegal_byte_sequence);
                        return error_;
                    }
                    continue;
                }
                error_ = zlib_error(result);
                return error_;
            }
            offset += count - static_cast<std::size_t>(state_->stream.avail_in);
        }
        return {};
    }

    rain_fn inflate_stream::finish(body_sink &sink, const std::size_t limit, std::size_t &total) -> std::error_code {
        static_cast<void>(sink);
        static_cast<void>(limit);
        static_cast<void>(total);
        if (error_) {
            return error_;
        }
        if (!state_) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        if (state_->members != 0 && state_->ended) {
            return {};
        }
        return std::make_error_code(std::errc::illegal_byte_sequence);
    }

    rain_fn inflate_stream::reset() -> std::error_code {
        if (!state_) {
            return std::make_error_code(std::errc::not_enough_memory);
        }
        const int result = inflateReset(&state_->stream);
        if (result != Z_OK) {
            error_ = zlib_error(result);
            return error_;
        }
        state_->ended = false;
        state_->members = 0;
        error_.clear();
        return {};
    }

    rain_fn inflate_stream::at_sync_point() noexcept -> bool {
        return ready() && inflateSyncPoint(&state_->stream) == 1;
    }

    rain_fn inflate_stream::finished() const noexcept -> bool {
        return state_ && state_->members != 0 && state_->ended;
    }

    rain_fn inflate_stream::ready() const noexcept -> bool {
        return state_ && !error_;
    }

    rain_fn inflate_stream::error() const noexcept -> std::error_code {
        return error_;
    }

    rain_fn negotiate_content_coding(const header_fields &headers) -> content_coding_negotiation {
        content_coding_negotiation result;
        const auto gzip = scan_coding_quality(headers, "gzip");
        const auto identity = scan_coding_quality(headers, "identity");
        const int gzip_quality = gzip.explicit_quality;
        const int identity_quality = identity.explicit_quality;
        const int wildcard_quality = gzip.wildcard_quality;
        const bool identity_seen = identity_quality >= 0;
        const bool wildcard_seen = wildcard_quality >= 0;
        const int effective_gzip = gzip_quality >= 0 ? gzip_quality : (wildcard_seen ? wildcard_quality : -1);
        const int effective_identity = identity_seen ? identity_quality : (wildcard_seen ? wildcard_quality : 1000);
        result.gzip_acceptable = effective_gzip > 0;
        result.identity_acceptable = effective_identity > 0;
        result.prefer_gzip =
            result.gzip_acceptable && (!result.identity_acceptable || !identity_seen || effective_gzip >= effective_identity);
        return result;
    }

    rain_fn response_uses_single_gzip(const response &reply) -> bool {
        bool seen = false;
        bool valid = true;
        for (const auto &field: reply.headers()) {
            if (!ascii_iequals(field.name, "Content-Encoding")) {
                continue;
            }
            auto remaining = core::text::string_view{field.value.data(), field.value.size()};
            for (;;) {
                const auto comma = remaining.find(',');
                const auto token = trim_ows(remaining.substr(0, comma));
                if (token.empty() || !(ascii_iequals(token, "gzip") || ascii_iequals(token, "x-gzip"))) {
                    valid = false;
                }
                if (valid && !seen) {
                    seen = true;
                } else if (valid) {
                    valid = false;
                }
                if (comma == core::text::string_view::npos) {
                    break;
                }
                remaining = remaining.substr(comma + 1);
            }
        }
        return seen && valid;
    }

    rain_fn remove_consumed_content_encoding(response &reply) -> void {
        auto fields = reply.headers();
        header_fields kept;
        for (auto &field: fields) {
            if (!ascii_iequals(field.name, "Content-Encoding") && !ascii_iequals(field.name, "Content-Length")) {
                kept.push_back(utility::move(field));
            }
        }
        reply.headers(utility::move(kept));
    }

    rain_fn compress_gzip(const core::text::string_view input, core::text::string &output) -> std::error_code {
        output.clear();
        deflate_stream deflater(gzip_window_bits);
        if (deflater.error()) {
            return deflater.error();
        }
        body_sink collect = [&output](const core::text::string_view bytes) -> std::error_code {
            output.append(bytes.data(), bytes.size());
            return {};
        };
        std::size_t offset = 0;
        while (offset < input.size()) {
            const auto remaining = input.size() - offset;
            const auto count = remaining < body_block_size ? remaining : body_block_size;
            if (const auto error = deflater.write(input.substr(offset, count), collect, true)) {
                return error;
            }
            offset += count;
        }
        return deflater.finish(collect);
    }

    rain_fn make_gzip_source(body_source source, const std::size_t max_input_size) -> body_source {
        auto state = core::memory::make_shared<gzip_source_state>(utility::move(source), max_input_size);
        return
            [state](core::text::string &output, const std::size_t maximum) -> std::error_code { return state->pull(output, maximum); };
    }

    rain_fn apply_server_compression(const server_options &options, const request &message, response &reply) -> std::error_code {
        if (!options.enable_compression) {
            return {};
        }
        const auto status = static_cast<unsigned int>(reply.status());
        if (status < 200 || status > 599) {
            return {};
        }
        if (status == 204 || status == 205 || status == 304) {
            if (!reply.streaming()) {
                reply.body({});
            }
            if (status == 304) {
                add_vary_accept_encoding(reply);
            }
            return {};
        }

        // A strong ETag identifies the exact representation selected by the handler.
        const bool can_recode = status != 206 && !has_field(reply.headers(), "Content-Range") && !has_content_encoding(reply) &&
                                !is_event_stream(reply.headers()) && !has_strong_etag(reply.headers());
        if (!can_recode) {
            if (!response_representation_acceptable(message.headers(), reply.headers())) {
                reply = response{http_code::not_acceptable};
                return {};
            }
            add_vary_accept_encoding(reply);
            return {};
        }
        const auto negotiation = negotiate_content_coding(message.headers());
        const bool streaming = reply.streaming();
        const auto &body = reply.body();
        const bool large_enough = streaming || body.size() >= options.compression_min_size;
        const bool compress = negotiation.gzip_acceptable && negotiation.prefer_gzip && large_enough;
        if (!compress) {
            if (!negotiation.identity_acceptable) {
                reply = response{http_code::not_acceptable};
                return {};
            }
            add_vary_accept_encoding(reply);
            return {};
        }
        add_vary_accept_encoding(reply);
        header_fields fields;
        for (const auto &field: reply.headers()) {
            if (!ascii_iequals(field.name, "Content-Length") && !ascii_iequals(field.name, "Content-Encoding")) {
                fields.push_back(field);
            }
        }
        if (streaming) {
            auto original = body_access::take(reply);
            if (!original) {
                return std::make_error_code(std::errc::invalid_argument);
            }
            fields.push_back({"Content-Encoding", "gzip"});
            reply.headers(utility::move(fields));
            reply.source(make_gzip_source(utility::move(original), options.max_response_body_size));
            return {};
        }
        core::text::string compressed;
        if (const auto error = compress_gzip({body.data(), body.size()}, compressed)) {
            return error;
        }
        fields.push_back({"Content-Encoding", "gzip"});
        reply.headers(utility::move(fields));
        reply.body({compressed.data(), compressed.size()});
        return {};
    }
}
#endif
