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
#ifndef RAINY_NETWORKING_HTTP_RESULT_HPP
#define RAINY_NETWORKING_HTTP_RESULT_HPP
#include <rainy/networking/http/response.hpp>
#include <system_error>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Holds an HTTP response or an error that prevented obtaining one.
     *
     * \lang simp-chinese
     * @brief 保存 HTTP 响应或导致无法获得响应的错误。
     */
    class RAINY_TOOLKIT_API result {
    public:
        /**
         * \lang english
         * @brief Stores a response.
         *
         * \lang simp-chinese
         * @brief 保存响应。
         */
        result(response value) noexcept;

        /**
         * \lang english
         * @brief Stores an error.
         *
         * \lang simp-chinese
         * @brief 保存错误。
         */
        result(std::error_code error) noexcept;

        /**
         * \lang english
         * @brief Tests whether a response is present.
         *
         * \lang simp-chinese
         * @brief 检查是否包含响应。
         */
        RAINY_NODISCARD explicit operator bool() const noexcept;

        /**
         * \lang english
         * @brief Tests whether a response is present.
         *
         * \lang simp-chinese
         * @brief 检查是否包含响应。
         */
        RAINY_NODISCARD bool has_value() const noexcept;

        /**
         * \lang english
         * @brief Returns the error code.
         *
         * \lang simp-chinese
         * @brief 返回错误码。
         */
        RAINY_NODISCARD std::error_code error() const noexcept;

        /**
         * \lang english
         * @brief Accesses the response. Throws if an error is present.
         *
         * \lang simp-chinese
         * @brief 访问响应。存在错误时抛出异常。
         */
        RAINY_NODISCARD response &operator*() &;
        /**
         * \lang english
         * @brief Returns a read-only response reference and throws if an error is present.
         *
         * \lang simp-chinese
         * @brief 返回只读响应引用，存在错误时抛出异常。
         */
        RAINY_NODISCARD const response &operator*() const &;

        /**
         * \lang english
         * @brief Returns a response pointer or null on error.
         *
         * \lang simp-chinese
         * @brief 返回响应指针，存在错误时返回空指针。
         */
        RAINY_NODISCARD response *operator->() noexcept;
        /**
         * \lang english
         * @brief Returns a read-only response pointer or null if an error is present.
         *
         * \lang simp-chinese
         * @brief 返回只读响应指针，存在错误时返回空指针。
         */
        RAINY_NODISCARD const response *operator->() const noexcept;

    private:
        response value_;
        std::error_code error_;
    };
}
#endif
