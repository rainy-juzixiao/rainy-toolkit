#include <rainy/core/type_traits.hpp>
#include <rainy/networking/http/request.hpp>
#include <rainy/networking/http/request.hpp>

namespace rainy::networking::http::implements {
    core::text::string make_string(core::text::string_view value) {
        return {value.data() == nullptr ? "" : value.data(), value.size()};
    }
}

namespace rainy::networking::http {
    request_target &request_target::scheme(core::text::string_view value) {
        auto replacement = implements::make_string(value);
        scheme_.swap(replacement);
        return *this;
    }

    request_target &request_target::host(core::text::string_view value) {
        auto replacement = implements::make_string(value);
        host_.swap(replacement);
        return *this;
    }

    request_target &request_target::port(port_type value) noexcept {
        port_.swap(value);
        return *this;
    }

    request_target &request_target::path(core::text::string_view value) {
        auto replacement = implements::make_string(value);
        path_.swap(replacement);
        return *this;
    }

    request_target &request_target::query(core::text::string_view value) {
        auto replacement = implements::make_string(value);
        query_.swap(replacement);
        return *this;
    }

    request_target &request_target::form(request_target_form value) noexcept {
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
        auto saved_form = form_;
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

    request::request(core::text::string_view method, target_type target, http_version version) :
        method_{implements::make_string(method)}, target_{utility::move(target)}, version_{version} {
    }

    request &request::method(core::text::string_view value) {
        auto replacement = implements::make_string(value);
        method_.swap(replacement);
        return *this;
    }

    request &request::target(target_type value) noexcept {
        target_.swap(value);
        return *this;
    }

    request &request::version(http_version value) noexcept {
        version_ = value;
        return *this;
    }

    request &request::headers(headers_type value) noexcept {
        headers_.swap(value);
        return *this;
    }

    request &request::body(core::text::string_view value) {
        auto replacement = implements::make_string(value);
        body_.swap(replacement);
        return *this;
    }

    void request::clear() noexcept {
        method_.clear();
        target_.clear();
        version_ = http_version::http_1_1;
        headers_.clear();
        body_.clear();
    }

    void request::swap(request &right) noexcept {
        method_.swap(right.method_);
        target_.swap(right.target_);
        auto saved_version = version_;
        version_ = right.version_;
        right.version_ = saved_version;
        headers_.swap(right.headers_);
        body_.swap(right.body_);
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
        return body_;
    }

    void swap(request_target &left, request_target &right) noexcept {
        left.swap(right);
    }

    void swap(request &left, request &right) noexcept {
        left.swap(right);
    }
}
