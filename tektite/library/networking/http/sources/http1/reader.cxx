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
#include <rainy/foundation/io/buffer.hpp>
#include <rainy/networking/http/implements/http1/connection.hpp>

namespace rainy::networking::http::implements {
    template <typename Stream>
    static core::text::string read_head(Stream &stream, core::text::string &pending, std::error_code &error, const bool exact,
                                        const std::size_t limit = 65536) {
        error.clear();
        for (;;) {
            if (const auto end = pending.find("\r\n\r\n"); end != core::text::string::npos) {
                if (end + 4 > limit) {
                    error = std::make_error_code(std::errc::message_size);
                    return {};
                }
                auto head = pending.substr(0, end + 4);
                pending.erase(0, end + 4);
                return head;
            }
            if (pending.size() >= limit) {
                error = std::make_error_code(std::errc::message_size);
                return {};
            }
            char buffer[4096];
            const auto count = stream.read_some(foundation::io::mutable_buffer{buffer, exact ? 1 : sizeof(buffer)}, error);
            if (error) {
                return {};
            }
            if (count == 0) {
                error = std::make_error_code(pending.empty() ? std::errc::not_connected : std::errc::protocol_error);
                return {};
            }
            pending.append(buffer, count);
        }
    }

    template <typename Stream>
    static core::text::string read_line(Stream &stream, core::text::string &pending, std::error_code &error) {
        error.clear();
        for (;;) {
            if (const auto end = pending.find("\r\n"); end != core::text::string::npos) {
                if (end + 2 > 65536) {
                    error = std::make_error_code(std::errc::message_size);
                    return {};
                }
                auto line = pending.substr(0, end);
                pending.erase(0, end + 2);
                return line;
            }
            if (pending.size() >= 65536) {
                error = std::make_error_code(std::errc::message_size);
                return {};
            }
            char buffer[4096];
            const auto count = stream.read_some(foundation::io::mutable_buffer{buffer, sizeof(buffer)}, error);
            if (error) {
                return {};
            }
            if (count == 0) {
                error = std::make_error_code(std::errc::io_error);
                return {};
            }
            pending.append(buffer, count);
        }
    }

    template <typename Stream>
    static core::text::string read_body(Stream &stream, core::text::string &pending, const std::size_t length, std::error_code &error) {
        error.clear();
        while (pending.size() < length) {
            char buffer[4096];
            const auto count = stream.read_some(foundation::io::mutable_buffer{buffer, sizeof(buffer)}, error);
            if (error) {
                return {};
            }
            if (count == 0) {
                error = std::make_error_code(std::errc::io_error);
                return {};
            }
            pending.append(buffer, count);
        }
        auto body = pending.substr(0, length);
        pending.erase(0, length);
        return body;
    }
}

namespace rainy::networking::http::http1 {
    core::text::string reader::head(http1::tcp_stream &stream, std::error_code &error, const bool exact) {
        return implements::read_head(stream, pending_, error, exact);
    }

    core::text::string reader::head(http1::tls_stream &stream, std::error_code &error, const bool exact) {
        return implements::read_head(stream, pending_, error, exact);
    }

    core::text::string reader::line(http1::tcp_stream &stream, std::error_code &error) {
        return implements::read_line(stream, pending_, error);
    }

    core::text::string reader::line(http1::tls_stream &stream, std::error_code &error) {
        return implements::read_line(stream, pending_, error);
    }

    core::text::string reader::body(http1::tcp_stream &stream, const std::size_t length, std::error_code &error) {
        return implements::read_body(stream, pending_, length, error);
    }

    core::text::string reader::body(http1::tls_stream &stream, const std::size_t length, std::error_code &error) {
        return implements::read_body(stream, pending_, length, error);
    }

    bool parse_chunk_size(core::text::string_view line, std::size_t &length) {
        if (const auto separator = line.find(';'); separator != core::text::string_view::npos) {
            auto extensions = line.substr(separator);
            while (!extensions.empty()) {
                while (!extensions.empty() && (extensions.front() == ' ' || extensions.front() == '\t')) {
                    extensions = extensions.substr(1);
                }
                if (extensions.empty() || extensions.front() != ';') {
                    return false;
                }
                extensions = extensions.substr(1);
                while (!extensions.empty() && (extensions.front() == ' ' || extensions.front() == '\t')) {
                    extensions = extensions.substr(1);
                }
                std::size_t token_length{};
                while (token_length < extensions.size() && implements::is_token(extensions.substr(token_length, 1))) {
                    ++token_length;
                }
                if (token_length == 0) {
                    return false;
                }
                extensions = extensions.substr(token_length);
                while (!extensions.empty() && (extensions.front() == ' ' || extensions.front() == '\t')) {
                    extensions = extensions.substr(1);
                }
                if (!extensions.empty() && extensions.front() == '=') {
                    extensions = extensions.substr(1);
                    while (!extensions.empty() && (extensions.front() == ' ' || extensions.front() == '\t')) {
                        extensions = extensions.substr(1);
                    }
                    if (!extensions.empty() && extensions.front() == '"') {
                        extensions = extensions.substr(1);
                        bool closed = false;
                        while (!extensions.empty()) {
                            if (extensions.front() == '"') {
                                extensions = extensions.substr(1);
                                closed = true;
                                break;
                            }
                            if (extensions.front() == '\\') {
                                extensions = extensions.substr(1);
                                if (extensions.empty()) {
                                    return false;
                                }
                            }
                            if (!implements::is_field_value(extensions.substr(0, 1))) {
                                return false;
                            }
                            extensions = extensions.substr(1);
                        }
                        if (!closed) {
                            return false;
                        }
                    } else {
                        token_length = 0;
                        while (token_length < extensions.size() && implements::is_token(extensions.substr(token_length, 1))) {
                            ++token_length;
                        }
                        if (token_length == 0) {
                            return false;
                        }
                        extensions = extensions.substr(token_length);
                    }
                }
                while (!extensions.empty() && (extensions.front() == ' ' || extensions.front() == '\t')) {
                    extensions = extensions.substr(1);
                }
                if (!extensions.empty() && extensions.front() != ';') {
                    return false;
                }
            }
            line = line.substr(0, separator);
            while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
                line = line.substr(0, line.size() - 1);
            }
        }
        if (line.empty()) {
            return false;
        }
        const auto result = core::text::from_chars(line.data(), line.data() + line.size(), length, 16);
        return result && result.ptr == line.data() + line.size();
    }
}

namespace rainy::networking::http::implements {
    bool valid_trailer(const core::text::string_view line) {
        const auto colon = line.find(':');
        return colon != core::text::string_view::npos && is_token(line.substr(0, colon)) && is_field_value(line.substr(colon + 1));
    }

    template <typename Stream>
    static core::text::string read_chunked_body(http1::reader &reader, Stream &stream, std::error_code &error,
                                                const std::size_t limit = core::text::string::max_size()) {
        core::text::string result;
        for (;;) {
            const auto line = reader.line(stream, error);
            if (error) {
                return {};
            }
            std::size_t length{};
            if (!http1::parse_chunk_size({line.data(), line.size()}, length)) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            if (length == 0) {
                std::size_t trailer_size{};
                for (;;) {
                    const auto trailer = reader.line(stream, error);
                    if (error) {
                        return {};
                    }
                    if (trailer.empty()) {
                        return result;
                    }
                    if (trailer_size > 65534 || trailer.size() > 65534 - trailer_size ||
                        !valid_trailer({trailer.data(), trailer.size()})) {
                        error = std::make_error_code(std::errc::invalid_argument);
                        return {};
                    }
                    trailer_size += trailer.size() + 2;
                }
            }
            if (length > limit - result.size()) {
                error = std::make_error_code(std::errc::message_size);
                return {};
            }
            const auto chunk = reader.body(stream, length, error);
            if (error) {
                return {};
            }
            const auto terminator = reader.line(stream, error);
            if (error) {
                return {};
            }
            if (!terminator.empty()) {
                error = std::make_error_code(std::errc::invalid_argument);
                return {};
            }
            result += chunk;
        }
    }
}

namespace rainy::networking::http::http1 {
    core::text::string reader::chunked_body(http1::tcp_stream &stream, std::error_code &error) {
        return implements::read_chunked_body(*this, stream, error);
    }

    core::text::string reader::chunked_body(http1::tls_stream &stream, std::error_code &error) {
        return implements::read_chunked_body(*this, stream, error);
    }
}

namespace rainy::networking::http::implements {
    template <typename Stream>
    static core::text::string read_until_eof(Stream &stream, core::text::string &pending, std::error_code &error,
                                             const std::size_t limit = core::text::string::max_size()) {
        error.clear();
        core::text::string result;
        if (pending.size() > limit) {
            error = std::make_error_code(std::errc::message_size);
            return {};
        }
        result.swap(pending);
        for (;;) {
            char buffer[4096];
            const auto count = stream.read_some(foundation::io::mutable_buffer{buffer, sizeof(buffer)}, error);
            if (error) {
                return {};
            }
            if (count == 0) {
                return result;
            }
            if (count > limit - result.size()) {
                error = std::make_error_code(std::errc::message_size);
                return {};
            }
            result.append(buffer, count);
        }
    }
}

namespace rainy::networking::http::http1 {
    core::text::string reader::until_eof(http1::tcp_stream &stream, std::error_code &error) {
        return implements::read_until_eof(stream, pending_, error);
    }

    core::text::string reader::until_eof(http1::tls_stream &stream, std::error_code &error) {
        return implements::read_until_eof(stream, pending_, error);
    }
}

namespace rainy::networking::http::http1 {
    core::text::string reader::head(connection &stream, std::error_code &error, const std::size_t limit,
                                    const core::text::string_view prefix) {
        if (!prefix.empty()) {
            pending_.append(prefix.data(), prefix.size());
        }
        return implements::read_head(stream, pending_, error, false, limit);
    }

    core::text::string reader::line(connection &stream, std::error_code &error) {
        return implements::read_line(stream, pending_, error);
    }

    std::size_t reader::read_some(connection &stream, core::text::string &out, std::size_t maximum, std::error_code &error) {
        error.clear();
        if (!pending_.empty()) {
            const auto count = (core::algorithm::min)(pending_.size(), maximum);
            out = pending_.substr(0, count);
            pending_.erase(0, count);
            return count;
        }
        out.resize(maximum);
        const auto count = stream.read_some(foundation::io::mutable_buffer{out.data(), maximum}, error);
        out.resize(count);
        return count;
    }

    core::text::string reader::body(connection &stream, const std::size_t length, std::error_code &error) {
        return implements::read_body(stream, pending_, length, error);
    }

    core::text::string reader::chunked_body(connection &stream, std::error_code &error, const std::size_t limit) {
        return implements::read_chunked_body(*this, stream, error, limit);
    }

    core::text::string reader::until_eof(connection &stream, std::error_code &error, const std::size_t limit) {
        return implements::read_until_eof(stream, pending_, error, limit);
    }
}
