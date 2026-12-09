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
