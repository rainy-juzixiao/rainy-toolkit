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
#include <rainy/networking/http/response.hpp>

namespace rainy::networking::http {
    response::response(http_code status, http_version version) noexcept : status_{status}, version_{version} {
    }

    response &response::status(http_code value) noexcept {
        status_ = value;
        return *this;
    }

    response &response::version(http_version value) noexcept {
        version_ = value;
        return *this;
    }

    response &response::headers(headers_type value) noexcept {
        headers_.swap(value);
        return *this;
    }

    response &response::header(core::text::string_view name, core::text::string_view value) {
        headers_.push_back({core::text::string(name), core::text::string(value)});
        return *this;
    }

    response &response::body(core::text::string_view value) {
        string_type replacement{value.data() == nullptr ? "" : value.data(), value.size()};
        body_.swap(replacement);
        return *this;
    }

    void response::clear() noexcept {
        status_ = http_code::ok;
        version_ = http_version::http_1_1;
        headers_.clear();
        body_.clear();
    }

    void response::swap(response &right) noexcept {
        auto saved_status = status_;
        status_ = right.status_;
        right.status_ = saved_status;
        auto saved_version = version_;
        version_ = right.version_;
        right.version_ = saved_version;
        headers_.swap(right.headers_);
        body_.swap(right.body_);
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

    void swap(response &left, response &right) noexcept {
        left.swap(right);
    }
}
