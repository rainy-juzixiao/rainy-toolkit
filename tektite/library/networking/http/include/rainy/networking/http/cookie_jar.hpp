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
#ifndef RAINY_NETWORKING_HTTP_COOKIE_JAR_HPP
#define RAINY_NETWORKING_HTTP_COOKIE_JAR_HPP
#include <cstddef>
#include <rainy/core/memory/shared_ptr.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/networking/http/request.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Stores HTTP cookies in an in-memory, bounded and thread-safe jar.
     *
     * @brief Cookies are matched by canonical host, path, Expires or Max-Age, and Secure.
     * Max-Age takes precedence over Expires. Without a public suffix list, a Domain attribute
     * is accepted only when it equals the origin host exactly (case-insensitively, with an
     * optional leading dot); IP literal origins reject Domain entirely. Cookies are never
     * sent to subdomains and HttpOnly/SameSite are recorded without browser policy enforcement.
     * The default capacity is 256 entries of at most 4096 name and value bytes.
     * No state is persisted.
     *
     * \lang simp-chinese
     * @brief 在内存中保存 HTTP Cookie，容量有界且线程安全。
     *
     * @brief 按规范化主机、路径、Expires 或 Max-Age 以及 Secure 匹配 Cookie。
     * Max-Age 优先于 Expires。由于没有公共后缀列表，只有当 Domain 与来源主机完全相同
     * （大小写不敏感，允许一个前导点）时才接受；IP 字面量来源拒绝 Domain。Cookie 不发送给子域，
     * HttpOnly 与 SameSite 只记录而不实施浏览器策略。默认容量为 256 项，每条名称与值最多
     * 4096 字节。不持久化任何状态。
     */
    class RAINY_TOOLKIT_API cookie_jar {
    public:
        /**
         * \lang english
         * @brief Creates an empty jar with the default 256 entry and 4096 byte limits.
         *
         * \lang simp-chinese
         * @brief 使用默认的 256 项与 4096 字节上限创建空 Cookie 容器。
         */
        cookie_jar();

        /**
         * \lang english
         * @brief Creates an empty jar with the supplied limits.
         *
         * @brief Limits are clamped to an absolute bound so the jar can never grow without limit.
         *
         * \lang simp-chinese
         * @brief 使用指定上限创建空 Cookie 容器。
         *
         * @brief 上限会被钳制到绝对边界，确保容器不会无界增长。
         */
        explicit cookie_jar(std::size_t max_entries, std::size_t max_cookie_bytes = 4096);

        ~cookie_jar();

        cookie_jar(cookie_jar &&right) noexcept;

        rain_fn operator=(cookie_jar &&right) noexcept -> cookie_jar &;

        cookie_jar(const cookie_jar &) = delete;

        rain_fn operator=(const cookie_jar &)->cookie_jar & = delete;

        /**
         * \lang english
         * @brief Processes one Set-Cookie field received for the origin.
         *
         * @brief Returns true when the field is valid and was stored or deleted an existing
         * cookie. Returns false when the field is malformed or rejected by the Domain policy.
         *
         * \lang simp-chinese
         * @brief 处理来源收到的一个 Set-Cookie 字段。
         *
         * @brief 字段有效且已保存或删除既有 Cookie 时返回 true；格式错误或被 Domain 策略拒绝时返回 false。
         */
        rain_fn store(const request_target &origin, core::text::string_view set_cookie) -> bool;

        /**
         * \lang english
         * @brief Builds the Cookie header value for a destination as an owned string.
         *
         * @brief Matching cookies are ordered by descending path length and then insertion order.
         *
         * \lang simp-chinese
         * @brief 为目标构造 Cookie 头字段值并返回独立拥有的字符串。
         *
         * @brief 匹配的 Cookie 按路径长度降序、再按插入顺序排列。
         */
        rain_fn header(const request_target &destination) const -> core::text::string;

        /**
         * \lang english
         * @brief Removes every stored cookie.
         *
         * \lang simp-chinese
         * @brief 删除全部已保存的 Cookie。
         */
        rain_fn clear() -> void;

        /**
         * \lang english
         * @brief Returns the number of non-expired stored cookies.
         *
         * \lang simp-chinese
         * @brief 返回尚未过期的 Cookie 数量。
         */
        RAINY_NODISCARD rain_fn size() const -> std::size_t;

    private:
        struct state;
        core::memory::shared_ptr<state> state_;
    };
}
#endif
