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
#include <rainy/core/type_traits.hpp>
#include <rainy/networking/http/implements/body.hpp>
#include <rainy/networking/http/implements/url_parts.hpp>
#include <rainy/networking/http/request.hpp>

namespace rainy::networking::http {
    request_target &request_target::scheme(const core::text::string_view value) {
        string_type replacement{value};
        scheme_.swap(replacement);
        return *this;
    }

    request_target &request_target::host(const core::text::string_view value) {
        string_type replacement{value};
        host_.swap(replacement);
        return *this;
    }

    request_target &request_target::port(port_type value) noexcept {
        port_.swap(value);
        return *this;
    }

    request_target &request_target::path(const core::text::string_view value) {
        string_type replacement{value};
        path_.swap(replacement);
        return *this;
    }

    request_target &request_target::query(const core::text::string_view value) {
        string_type replacement{value};
        query_.swap(replacement);
        return *this;
    }

    request_target &request_target::form(const request_target_form value) noexcept {
        form_ = value;
        return *this;
    }

    void request_target::clear() noexcept {
        scheme_.clear();
        host_.clear();
        port_.reset();
        path_.clear();
        query_.clear();
        form_ = request_target_form::origin;
    }

    void request_target::swap(request_target &right) noexcept {
        scheme_.swap(right.scheme_);
        host_.swap(right.host_);
        port_.swap(right.port_);
        path_.swap(right.path_);
        query_.swap(right.query_);
        const auto saved_form = form_;
        form_ = right.form_;
        right.form_ = saved_form;
    }

    const request_target::string_type &request_target::scheme() const noexcept {
        return scheme_;
    }

    const request_target::string_type &request_target::host() const noexcept {
        return host_;
    }

    const request_target::port_type &request_target::port() const noexcept {
        return port_;
    }

    const request_target::string_type &request_target::path() const noexcept {
        return path_;
    }

    const request_target::string_type &request_target::query() const noexcept {
        return query_;
    }

    request_target_form request_target::form() const noexcept {
        return form_;
    }

    request::request(const core::text::string_view method, target_type target, const http_version version) :
        method_{method}, target_{utility::move(target)}, version_{version} {
    }

    request::request(const request &right) :
        path_params_(right.path_params_), method_(right.method_), target_(right.target_), version_(right.version_),
        headers_(right.headers_), body_(right.body_stream_ && right.body_stream_->incoming ? string_type{} : right.body_),
        body_stream_(right.body_stream_) {
    }

    request &request::operator=(const request &right) {
        if (this != &right) {
            request copy(right);
            swap(copy);
        }
        return *this;
    }

    request &request::method(const core::text::string_view value) {
        string_type replacement{value};
        method_.swap(replacement);
        return *this;
    }

    request &request::target(target_type value) noexcept {
        target_.swap(value);
        return *this;
    }

    request &request::version(const http_version value) noexcept {
        version_ = value;
        return *this;
    }

    request &request::headers(headers_type value) noexcept {
        headers_.swap(value);
        return *this;
    }

    request &request::body(const core::text::string_view value) {
        string_type replacement{value};
        body_stream_.reset();
        body_.swap(replacement);
        return *this;
    }

    request &request::source(body_source value) {
        body_stream_ = value ? core::memory::make_shared<implements::body_stream>(utility::move(value)) : nullptr;
        body_.clear();
        return *this;
    }

    bool request::streaming() const noexcept {
        if (!body_stream_) {
            return false;
        }
        foundation::concurrency::unique_lock lock(body_stream_->mutex);
        return body_stream_->next && (!body_stream_->consumer || body_stream_->consumer == this);
    }

    void request::clear() noexcept {
        body_stream_.reset();
        path_params_.clear();
        method_.clear();
        target_.clear();
        version_ = http_version::http_1_1;
        headers_.clear();
        body_.clear();
    }

    void request::swap(request &right) noexcept {
        path_params_.swap(right.path_params_);
        method_.swap(right.method_);
        target_.swap(right.target_);
        const auto saved_version = version_;
        version_ = right.version_;
        right.version_ = saved_version;
        headers_.swap(right.headers_);
        body_.swap(right.body_);
        body_stream_.swap(right.body_stream_);
    }

    const request::string_type &request::method() const noexcept {
        return method_;
    }

    const request::target_type &request::target() const noexcept {
        return target_;
    }

    http_version request::version() const noexcept {
        return version_;
    }

    const request::headers_type &request::headers() const noexcept {
        return headers_;
    }

    const request::string_type &request::body() const noexcept {
        if (body_stream_ && body_stream_->incoming && body_.empty()) {
            try {
                body_sink collect = [&](core::text::string_view bytes) -> std::error_code {
                    body_.append(bytes.data(), bytes.size());
                    return {};
                };
                if (implements::body_access::consume(body_stream_, this, collect)) {
                    body_.clear();
                }
            } catch (...) {
                body_.clear();
            }
        }
        return body_;
    }

    std::error_code request::body_error() const noexcept {
        return implements::body_access::error(body_stream_);
    }

    result request::read_body(body_sink sink) const {
        const auto error = body_stream_ && body_stream_->incoming ? implements::body_access::consume(body_stream_, this, sink)
                                                                  : implements::push_body(sink, body_);
        return error ? result{error} : result{response{}};
    }

    core::text::string_view request::header(core::text::string_view name) const noexcept {
        for (const auto &[field_name, value]: headers_) {
            if (implements::ascii_iequals(field_name, name)) {
                return {value.data(), value.size()};
            }
        }
        return {};
    }

    core::text::string_view request::path_param(const core::text::string_view name) const noexcept {
        for (const auto &[name_, value]: path_params_) {
            if (core::text::string_view{name_.data(), name_.size()} == name) {
                return {value.data(), value.size()};
            }
        }
        return {};
    }

    void swap(request_target &left, request_target &right) noexcept {
        left.swap(right);
    }

    void swap(request &left, request &right) noexcept {
        left.swap(right);
    }
}
