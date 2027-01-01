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
#ifndef RAINY_NETWORKING_WEBSOCKET_BENCHMARK_SUPPORT_HPP
#define RAINY_NETWORKING_WEBSOCKET_BENCHMARK_SUPPORT_HPP

#include <rainy/networking/http/benchmarks/http_benchmark_support.hpp>
#include <rainy/networking/websocket.hpp>

namespace rainy::networking::websocket::benchmarks {
    using core::text::string;
    using core::text::string_view;
    using http::benchmarks::case_metadata;
    using http::benchmarks::case_result;
    using http::benchmarks::sample_collector;

    /**
     * \lang english
     * @brief Runs one loopback WebSocket listener on an operating system assigned port.
     *
     * \lang simp-chinese
     * @brief 在操作系统分配的端口上运行一个本机 WebSocket 监听器。
     */
    class loopback_socket_service {
    public:
        explicit loopback_socket_service(server_options options) : service_(utility::move(options)) {
        }

        loopback_socket_service(const loopback_socket_service &) = delete;
        loopback_socket_service &operator=(const loopback_socket_service &) = delete;

        ~loopback_socket_service() {
            stop();
        }

        rain_fn start(server::handler_type handler) -> std::error_code {
            const std::error_code bound = service_.bind();
            if (bound) {
                return bound;
            }
            port_ = service_.local_address().port;
            worker_.start([this, callback = utility::move(handler)]() mutable { error_ = service_.serve(utility::move(callback)); });
            return {};
        }

        rain_fn stop() -> void {
            service_.stop();
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        RAINY_NODISCARD rain_fn url(string_view scheme = "ws", string_view target = "/echo") const -> string {
            char digits[8];
            const auto converted = core::text::to_chars(digits, digits + sizeof(digits), port_);
            string value{scheme};
            value += "://127.0.0.1:";
            value.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            value.append(target.data(), target.size());
            return value;
        }

        RAINY_NODISCARD rain_fn port() const -> std::uint16_t {
            return port_;
        }

        RAINY_NODISCARD rain_fn serve_error() const -> std::error_code {
            return error_;
        }

    private:
        server service_;
        foundation::concurrency::thread worker_;
        std::uint16_t port_{0};
        std::error_code error_;
    };

    /**
     * \lang english
     * @brief Returns the process wide result sink of the WebSocket benchmarks.
     *
     * \lang simp-chinese
     * @brief 返回 WebSocket benchmark 的进程级结果收集器。
     */
    inline rain_fn shared_results() -> http::benchmarks::result_sink & {
        static http::benchmarks::result_sink sink{"websocket_benchmark_raw"};
        return sink;
    }

    /**
     * \lang english
     * @brief Records one measured workload and publishes its counters to the benchmark report.
     *
     * \lang simp-chinese
     * @brief 记录一个被测负载，并把计数发布到 benchmark 报告。
     */
    inline rain_fn publish(benchmark::State &state, const case_result &value) -> void {
        shared_results().append(value);
        http::benchmarks::publish_counters(state, value);
    }

    /**
     * \lang english
     * @brief Records a workload that could not be measured and explains why.
     *
     * \lang simp-chinese
     * @brief 记录无法测量的负载并说明原因。
     */
    inline rain_fn publish_error(benchmark::State &state, const case_metadata &metadata, const string &reason) -> void {
        case_result value;
        value.metadata = metadata;
        value.first_error = reason;
        value.status = "error";
        shared_results().append(value);
        state.SkipWithError(reason.c_str());
    }

    inline rain_fn publish_skipped(benchmark::State &state, const case_metadata &metadata, const string &reason) -> void {
        case_result value;
        value.metadata = metadata;
        value.metadata.notes = reason;
        value.status = "skipped";
        shared_results().append(value);
        state.SkipWithMessage(reason.c_str());
    }

    /**
     * \lang english
     * @brief Checks one echoed message and updates the matching outcome counters.
     *
     * \lang simp-chinese
     * @brief 校验一条回显消息并更新对应的结果计数。
     */
    inline rain_fn verify_echo(const result &sent, const result &received, const message &echoed, message_type type,
                               const string &payload, sample_collector &collector) -> void {
        if (!sent || !received) {
            const std::error_code error = !sent ? sent.error() : received.error();
            if (error == std::errc::timed_out) {
                collector.add_timeout(error);
            } else {
                collector.add_failure(error);
            }
            return;
        }
        if (echoed.type != type || echoed.data != payload) {
            collector.add_content_mismatch();
            return;
        }
        collector.add_success();
        collector.add_bytes(payload.size() * 2u);
    }
}

#endif
