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
#ifndef RAINY_FOUNDATION_IO_NET_DEADLINE_STREAM_HPP
#define RAINY_FOUNDATION_IO_NET_DEADLINE_STREAM_HPP

#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/foundation/io/buffer.hpp>
#include <rainy/foundation/io/network/implements/sock.hpp>
#include <rainy/foundation/io/network/ssl/context.hpp>

namespace rainy::foundation::io::net::implements {
    using clock = std::chrono::steady_clock;
    using deadline = clock::time_point;
    using io_count = std::size_t;

    RAINY_TOOLKIT_API deadline after(std::chrono::milliseconds duration) noexcept;

    enum class transport_error {
        tls_failure = 1
    };

    RAINY_TOOLKIT_API std::error_code make_error_code(transport_error error) noexcept;

    struct transport_address {
        core::text::string host;
        std::uint16_t port{0};
    };

    class RAINY_TOOLKIT_API deadline_stream {
    public:
        deadline_stream() = default;
        ~deadline_stream();
        deadline_stream(const deadline_stream &) = delete;
        deadline_stream &operator=(const deadline_stream &) = delete;

        std::error_code connect(const core::text::string &host, std::uint16_t port);
        std::error_code handshake(ssl::context &context, const core::text::string &name, bool verify_hostname,
                                  core::text::string_view protocol);
        void set_deadline(deadline limit) noexcept;
        void set_read_deadline(deadline idle_limit, std::chrono::milliseconds read_timeout,
                               const core::concurrency::atomic<bool> &stop) noexcept;
        void finish_waiting_for_read() noexcept;
        void set_cancel_flag(const core::concurrency::atomic<bool> &cancel) noexcept;
        bool readable() const noexcept;
#if RAINY_USING_WINDOWS
        /**
         * \lang english
         * @brief Signals the driver's event on read or close. Pass nullptr to detach before releasing the event.
         *
         * \lang simp-chinese
         * @brief 可读或关闭时通知驱动事件。释放事件前传入 nullptr 解除关联。
         */
        RAINY_NODISCARD rain_fn notify_readable(void *event) noexcept -> bool;
#endif
        rain_fn wait_readable(deadline limit, const core::concurrency::atomic<bool> &stop) noexcept -> std::error_code;
        bool reusable() const noexcept;
        bool encrypted() const noexcept;
        core::text::string_view negotiated_protocol() const noexcept;
        void interrupt() const noexcept;
        void close() noexcept;
        void abort() noexcept;
        io_count read_some(mutable_buffer buffer, std::error_code &error) noexcept;
        io_count write_some(const_buffer buffer, std::error_code &error) noexcept;

    private:
        friend class deadline_listener;

        void close(bool notify_peer) noexcept;
        io_count transfer(void *buffer, io_count size, bool write, std::error_code &error) noexcept;
        std::error_code check_deadline() const noexcept;

        native_socket_t socket_{invalid_socket_value};
        bool associated_{false};
        void *tls_{nullptr};
        deadline limit_{(deadline::max)()};
        const core::concurrency::atomic<bool> *cancel_{nullptr};
        const core::concurrency::atomic<bool> *stop_while_idle_{nullptr};
        std::chrono::milliseconds read_timeout_{};
    };

    class RAINY_TOOLKIT_API deadline_listener {
    public:
        deadline_listener() = default;
        ~deadline_listener();
        deadline_listener(const deadline_listener &) = delete;
        deadline_listener &operator=(const deadline_listener &) = delete;

        std::error_code bind(const transport_address &requested, transport_address &bound);
        std::error_code accept(deadline_stream &stream, const core::concurrency::atomic<bool> &stop, deadline limit);
        void close() noexcept;
        bool is_open() const noexcept;

    private:
        native_socket_t socket_{invalid_socket_value};
        bool associated_{false};
    };

    RAINY_TOOLKIT_API std::error_code load_tls_identity(ssl::context &context, const core::text::string &certificate,
                                                        const core::text::string &key, bool required);
    RAINY_TOOLKIT_API std::error_code load_tls_trust(ssl::context &context, const core::text::string &ca_file);
}
#endif
