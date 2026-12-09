#include <rainy/networking/http/result.hpp>

namespace rainy::networking::http {
    result::result(response value) noexcept : value_(utility::move(value)) {
    }

    result::result(const std::error_code error) noexcept : error_(error) {
    }

    result::operator bool() const noexcept {
        return has_value();
    }

    bool result::has_value() const noexcept {
        return !error_;
    }

    std::error_code result::error() const noexcept {
        return error_;
    }

    response &result::operator*() & {
        if (error_) {
            throw std::system_error(error_);
        }
        return value_;
    }

    const response &result::operator*() const & {
        if (error_) {
            throw std::system_error(error_);
        }
        return value_;
    }

    response *result::operator->() noexcept {
        return has_value() ? &value_ : nullptr;
    }

    const response *result::operator->() const noexcept {
        return has_value() ? &value_ : nullptr;
    }
}
