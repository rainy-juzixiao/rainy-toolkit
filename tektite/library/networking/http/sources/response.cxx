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
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <rainy/networking/http/response.hpp>

namespace rainy::networking::http {
    response::response(const http_code status, const http_version version) noexcept : status_{status}, version_{version} {
    }

    response &response::status(const http_code value) noexcept {
        status_ = value;
        return *this;
    }

    response &response::version(const http_version value) noexcept {
        version_ = value;
        return *this;
    }

    response &response::headers(headers_type value) noexcept {
        headers_.swap(value);
        return *this;
    }

    response &response::header(const core::text::string_view name, const core::text::string_view value) {
        headers_.push_back({core::text::string(name), core::text::string(value)}); // NOLINT
        return *this;
    }

    response &response::body(const core::text::string_view value) {
        string_type replacement{value.data() == nullptr ? "" : value.data(), value.size()};
        body_stream_.reset();
        body_.swap(replacement);
        return *this;
    }

    response &response::content_type(const core::text::string_view value) {
        for (auto &field: headers_) {
            if (implements::ascii_iequals(field.name, "Content-Type")) {
                field.value = value;
                return *this;
            }
        }
        headers_.push_back({core::text::string("Content-Type"), core::text::string(value)}); // NOLINT
        return *this;
    }

    response &response::source(body_source value) {
        body_stream_ = value ? core::memory::make_shared<implements::body_stream>(utility::move(value)) : nullptr;
        body_.clear();
        return *this;
    }

    bool response::streaming() const noexcept {
        if (!body_stream_) {
            return false;
        }
        foundation::concurrency::unique_lock lock(body_stream_->mutex);
        return static_cast<bool>(body_stream_->next);
    }

    void response::clear() noexcept {
        body_stream_.reset();
        status_ = http_code::ok;
        version_ = http_version::http_1_1;
        headers_.clear();
        body_.clear();
    }

    void response::swap(response &right) noexcept {
        const auto saved_status = status_;
        status_ = right.status_;
        right.status_ = saved_status;
        const auto saved_version = version_;
        version_ = right.version_;
        right.version_ = saved_version;
        headers_.swap(right.headers_);
        body_.swap(right.body_);
        body_stream_.swap(right.body_stream_);
    }

    http_code response::status() const noexcept {
        return status_;
    }

    http_version response::version() const noexcept {
        return version_;
    }

    const response::headers_type &response::headers() const noexcept {
        return headers_;
    }

    const response::string_type &response::body() const noexcept {
        return body_;
    }

    response::string_type response::content_type() const noexcept {
        for (const auto &[field_name, field_value]: headers_) {
            if (implements::ascii_iequals(field_name, "Content-Type")) {
                return field_value;
            }
        }
        return {};
    }

    response response::ok(const core::text::string_view body, headers_type headers) noexcept {
        response result{http_code::ok};
        result.body(body);
        result.headers_.swap(headers);
        return result;
    }

    response response::error() noexcept {
        return response{http_code::internal_server_error};
    }

    void swap(response &left, response &right) noexcept {
        left.swap(right);
    }
}
