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
#ifndef RAINY_NETWORKING_HTTP_BENCHMARK_SUPPORT_HPP
#define RAINY_NETWORKING_HTTP_BENCHMARK_SUPPORT_HPP

#include <benchmark/benchmark.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <rainy/core/algorithm/sorting.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/platform.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/core/text/string.hpp>
#include <rainy/core/text/string_view.hpp>
#include <rainy/foundation/concurrency/mutex.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/options.hpp>
#include <rainy/networking/http/response.hpp>
#include <rainy/networking/http/server.hpp>
#include <stdexcept>
#include <system_error>

#if RAINY_USING_WINDOWS
// clang-format off
#include <windows.h>
#include <psapi.h>
// clang-format on
#else
#include <sys/resource.h>
#endif

namespace rainy::networking::http::benchmarks {
    using core::text::string;
    using core::text::string_view;

    /**
     * \lang english
     * @brief Describes the machine, compiler and build configuration of one benchmark process.
     *
     * \lang simp-chinese
     * @brief 描述一次 benchmark 进程所在的机器、编译器与构建配置。
     */
    struct environment_info {
        string os;
        string compiler;
        string build_type;
        string cxx_standard;
        string compression;
        string http3;
    };

    /**
     * \lang english
     * @brief Holds process CPU time and memory counters sampled at one instant.
     *
     * \lang simp-chinese
     * @brief 保存某一时刻采样的进程 CPU 时间与内存计数。
     */
    struct resource_sample {
        double user_cpu_ms{0.0};
        double system_cpu_ms{0.0};
        std::uint64_t peak_rss_bytes{0};
        std::uint64_t working_set_bytes{0};
    };

    /**
     * \lang english
     * @brief Identifies one measured workload for the raw result files.
     *
     * \lang simp-chinese
     * @brief 为原始结果文件标识一个被测负载。
     */
    struct case_metadata {
        string name;
        string protocol;
        string connection_model;
        string payload_kind;
        std::size_t payload_bytes{0};
        unsigned concurrency{1};
        unsigned threads{1};
        string notes;
    };

    /**
     * \lang english
     * @brief Holds the aggregated outcome of one measured workload.
     *
     * \lang simp-chinese
     * @brief 保存一个被测负载的聚合结果。
     */
    struct case_result {
        case_metadata metadata;
        string status{"measured"};
        string first_error;
        std::size_t requests{0};
        std::size_t samples{0};
        std::size_t success{0};
        std::size_t failed{0};
        std::size_t timed_out{0};
        std::size_t protocol_mismatch{0};
        std::size_t content_mismatch{0};
        std::size_t status_mismatch{0};
        double elapsed_ms{0.0};
        double attempts_per_s{};
        std::size_t success_samples{};
        std::size_t failure_samples{};
        std::size_t verified_bytes{};
        std::size_t max_body_block_bytes{};
        double failure_p50_us{};
        double failure_p95_us{};
        double failure_p99_us{};
        double throughput_rps{0.0};
        double throughput_mib_per_s{0.0};
        double p50_us{0.0};
        double p95_us{0.0};
        double p99_us{0.0};
        double min_us{0.0};
        double max_us{0.0};
        double mean_us{0.0};
        resource_sample start_resources;
        resource_sample end_resources;
    };

    /**
     * \lang english
     * @brief Reads an environment variable or returns the supplied fallback.
     *
     * \lang simp-chinese
     * @brief 读取环境变量，缺失时返回给定默认值。
     */
    inline rain_fn environment_text(const char *name, const char *fallback) -> string {
        const char *value = std::getenv(name);
        return value != nullptr && value[0] != '\0' ? string{value} : string{fallback};
    }

    /**
     * \lang english
     * @brief Reads an unsigned environment variable or returns the supplied fallback.
     *
     * \lang simp-chinese
     * @brief 读取无符号环境变量，缺失或非法时返回给定默认值。
     */
    inline rain_fn environment_size(const char *name, std::size_t fallback) -> std::size_t {
        const char *value = std::getenv(name);
        if (value == nullptr || value[0] == '\0') {
            return fallback;
        }
        char *end = nullptr;
        const unsigned long long parsed = std::strtoull(value, &end, 10);
        if (end == value || *end != '\0' || *value == '-' || parsed > (std::numeric_limits<std::size_t>::max)()) {
            return fallback;
        }
        return static_cast<std::size_t>(parsed);
    }

    /**
     * \lang english
     * @brief Formats an unsigned value using the Rainy character conversion facility.
     *
     * \lang simp-chinese
     * @brief 使用 Rainy 字符转换设施格式化无符号值。
     */
    inline rain_fn to_text(std::size_t value) -> string {
        char digits[24];
        const auto converted = core::text::to_chars(digits, digits + sizeof(digits), static_cast<unsigned long long>(value));
        return string{digits, static_cast<std::size_t>(converted.ptr - digits)};
    }

    /**
     * \lang english
     * @brief Formats a floating point value with a fixed number of decimals.
     *
     * \lang simp-chinese
     * @brief 以固定小数位数格式化浮点值。
     */
    inline rain_fn format_double(double value, int precision = 3) -> string {
        char buffer[64];
        const int written = std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
        return written > 0 ? string{buffer, static_cast<std::size_t>(written)} : string{"0"};
    }

    /**
     * \lang english
     * @brief Describes the operating system, compiler and build configuration.
     *
     * \lang simp-chinese
     * @brief 描述操作系统、编译器与构建配置。
     */
    inline rain_fn describe_environment() -> environment_info {
        environment_info info;
#if RAINY_USING_WINDOWS
        info.os = "windows";
#elif RAINY_USING_LINUX
        info.os = "linux";
#elif RAINY_USING_MACOS
        info.os = "macos";
#else
        info.os = "unknown";
#endif
#if defined(_MSC_VER) && !defined(__clang__)
        info.compiler = "msvc " + format_double(static_cast<double>(_MSC_VER) / 100.0, 2);
#elif defined(__clang__)
        info.compiler = "clang " + format_double(static_cast<double>(__clang_major__), 0);
#elif defined(__GNUC__)
        info.compiler = "gcc " + format_double(static_cast<double>(__GNUC__), 0);
#else
        info.compiler = "unknown";
#endif
#ifdef NDEBUG
        info.build_type = "release";
#else
        info.build_type = "debug";
#endif
#if defined(_MSVC_LANG)
        info.cxx_standard = format_double(static_cast<double>(_MSVC_LANG), 0);
#else
        info.cxx_standard = format_double(static_cast<double>(__cplusplus), 0);
#endif
#if RAINY_HAS_COMPRESSION
        info.compression = "on";
#else
        info.compression = "off";
#endif
#if RAINY_HAS_HTTP3
        info.http3 = "required";
#else
        info.http3 = "absent";
#endif
        return info;
    }

    /**
     * \lang english
     * @brief Samples process CPU time and memory counters.
     *
     * \lang simp-chinese
     * @brief 采样进程 CPU 时间与内存计数。
     */
    inline rain_fn read_resources() -> resource_sample {
        resource_sample sample;
#if RAINY_USING_WINDOWS
        FILETIME creation{};
        FILETIME exit{};
        FILETIME kernel{};
        FILETIME user{};
        if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user) != 0) {
            ULARGE_INTEGER kernel_value{};
            ULARGE_INTEGER user_value{};
            kernel_value.LowPart = kernel.dwLowDateTime;
            kernel_value.HighPart = kernel.dwHighDateTime;
            user_value.LowPart = user.dwLowDateTime;
            user_value.HighPart = user.dwHighDateTime;
            sample.system_cpu_ms = static_cast<double>(kernel_value.QuadPart) / 10000.0;
            sample.user_cpu_ms = static_cast<double>(user_value.QuadPart) / 10000.0;
        }
        PROCESS_MEMORY_COUNTERS counters{};
        counters.cb = sizeof(counters);
        if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) {
            sample.peak_rss_bytes = static_cast<std::uint64_t>(counters.PeakWorkingSetSize);
            sample.working_set_bytes = static_cast<std::uint64_t>(counters.WorkingSetSize);
        }
#else
        struct rusage usage{};
        if (getrusage(RUSAGE_SELF, &usage) == 0) {
            sample.user_cpu_ms =
                static_cast<double>(usage.ru_utime.tv_sec) * 1000.0 + static_cast<double>(usage.ru_utime.tv_usec) / 1000.0;
            sample.system_cpu_ms =
                static_cast<double>(usage.ru_stime.tv_sec) * 1000.0 + static_cast<double>(usage.ru_stime.tv_usec) / 1000.0;
#if RAINY_USING_MACOS
            sample.peak_rss_bytes = static_cast<std::uint64_t>(usage.ru_maxrss);
#else
            sample.peak_rss_bytes = static_cast<std::uint64_t>(usage.ru_maxrss) * 1024u;
#endif
            // getrusage has no current RSS counter. Zero means unavailable.
        }
#endif
        return sample;
    }

    /**
     * \lang english
     * @brief Returns the byte a deterministic payload generator produces at one offset.
     *
     * \lang simp-chinese
     * @brief 返回确定性负载生成器在指定偏移处产生的字节。
     */
    inline rain_fn pattern_byte(std::size_t offset) -> char {
        return static_cast<char>((offset * 31u + 7u) & 0xffu);
    }

    /**
     * \lang english
     * @brief Builds a fixed payload that is either highly compressible or effectively incompressible.
     *
     * \lang simp-chinese
     * @brief 生成高度可压缩或基本不可压缩的固定负载。
     */
    inline rain_fn make_payload(std::size_t size, bool compressible) -> string {
        string payload;
        payload.resize(size);
        if (compressible) {
            static constexpr char block[] = "rainy-toolkit networking benchmark payload block ";
            const std::size_t block_size = sizeof(block) - 1;
            for (std::size_t index = 0; index < size; ++index) {
                payload[index] = block[index % block_size];
            }
            return payload;
        }
        std::uint64_t state = 0x9e3779b97f4a7c15ull;
        for (std::size_t index = 0; index < size; ++index) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            payload[index] = static_cast<char>(state & 0xffu);
        }
        return payload;
    }

    /**
     * \lang english
     * @brief Builds a deterministic high entropy payload that is valid UTF-8 text.
     *
     * @brief Random bytes cannot be carried by a WebSocket text message, so text workloads use printable ASCII.
     *
     * \lang simp-chinese
     * @brief 生成确定性高熵且合法的 UTF-8 文本负载。
     *
     * @brief 随机字节无法通过 WebSocket 文本消息承载，因此文本负载使用可打印 ASCII。
     */
    inline rain_fn make_text_payload(std::size_t size) -> string {
        string payload;
        payload.resize(size);
        std::uint64_t state = 0x9e3779b97f4a7c15ull;
        for (std::size_t index = 0; index < size; ++index) {
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            payload[index] = static_cast<char>(0x20u + static_cast<unsigned>(state % 95u));
        }
        return payload;
    }

    /**
     * \lang english
     * @brief Compares two ASCII field names without regard to case.
     *
     * \lang simp-chinese
     * @brief 以不区分大小写的方式比较两个 ASCII 字段名。
     */
    inline rain_fn equals_ignore_case(string_view left, string_view right) -> bool {
        if (left.size() != right.size()) {
            return false;
        }
        for (std::size_t index = 0; index < left.size(); ++index) {
            char left_value = left[index];
            char right_value = right[index];
            if (left_value >= 'A' && left_value <= 'Z') {
                left_value = static_cast<char>(left_value - 'A' + 'a');
            }
            if (right_value >= 'A' && right_value <= 'Z') {
                right_value = static_cast<char>(right_value - 'A' + 'a');
            }
            if (left_value != right_value) {
                return false;
            }
        }
        return true;
    }

    /**
     * \lang english
     * @brief Returns the first response header with the supplied name, or an empty view.
     *
     * \lang simp-chinese
     * @brief 返回名称匹配的首个响应头字段，缺失时返回空视图。
     */
    inline rain_fn response_header(const response &value, string_view name) -> string_view {
        for (const auto &field: value.headers()) {
            if (equals_ignore_case(field.name, name)) {
                return field.value;
            }
        }
        return {};
    }

    /**
     * \lang english
     * @brief Returns the directory holding the loopback TLS fixtures used by the benchmarks.
     *
     * @brief The RAINY_NET_BENCH_TLS_DIR environment variable overrides the source relative default.
     *
     * \lang simp-chinese
     * @brief 返回 benchmark 使用的本机 TLS 夹具目录。
     *
     * @brief RAINY_NET_BENCH_TLS_DIR 环境变量可覆盖默认的源码相对路径。
     */
    inline rain_fn tls_fixture_directory() -> string {
        const char *override_value = std::getenv("RAINY_NET_BENCH_TLS_DIR");
        if (override_value != nullptr && override_value[0] != '\0') {
            return string{override_value};
        }
        return RAINY_BENCH_FIXTURES;
    }

    /**
     * \lang english
     * @brief Reports whether a regular file can be opened for reading.
     *
     * \lang simp-chinese
     * @brief 判断指定常规文件是否可读。
     */
    inline rain_fn file_readable(const string &path) -> bool {
        std::ifstream stream(path.c_str());
        return stream.good();
    }

    /**
     * \lang english
     * @brief Collects per request latency samples and outcome counters of one workload.
     *
     * \lang simp-chinese
     * @brief 收集一个负载的逐请求延迟样本与结果计数。
     */
    class sample_collector {
    public:
        // A sampled operation is committed only after validation chooses its outcome.
        rain_fn add_latency(std::chrono::nanoseconds value) -> void {
            pending_us_ = static_cast<double>(value.count()) / 1000.0;
        }

        rain_fn add_success() -> void {
            record_latency(latencies_us_);
            ++success_;
        }

        rain_fn add_failure(std::error_code error = {}) -> void {
            record_latency(failures_us_);
            ++failed_;
            record_error(error);
        }

        rain_fn add_timeout(std::error_code error = {}) -> void {
            record_latency(failures_us_);
            ++timed_out_;
            record_error(error);
        }

        rain_fn add_protocol_mismatch() -> void {
            record_latency(failures_us_);
            ++protocol_mismatch_;
        }

        rain_fn add_content_mismatch() -> void {
            record_latency(failures_us_);
            ++content_mismatch_;
        }

        rain_fn add_status_mismatch() -> void {
            record_latency(failures_us_);
            ++status_mismatch_;
        }

        rain_fn observe_block(std::size_t size) -> void {
            if (size > largest_block_) {
                largest_block_ = size;
            }
        }

        rain_fn add_bytes(std::size_t value) -> void {
            bytes_ += value;
        }

        rain_fn merge(const sample_collector &other) -> void {
            for (const double value: other.latencies_us_) {
                latencies_us_.push_back(value);
            }
            for (const double value: other.failures_us_) {
                failures_us_.push_back(value);
            }
            observe_block(other.largest_block_);
            success_ += other.success_;
            failed_ += other.failed_;
            timed_out_ += other.timed_out_;
            protocol_mismatch_ += other.protocol_mismatch_;
            content_mismatch_ += other.content_mismatch_;
            status_mismatch_ += other.status_mismatch_;
            bytes_ += other.bytes_;
            if (first_error_.empty()) {
                first_error_ = other.first_error_;
            }
        }

        RAINY_NODISCARD rain_fn requests() const -> std::size_t {
            return success_ + failed_ + timed_out_ + protocol_mismatch_ + content_mismatch_ + status_mismatch_;
        }

        RAINY_NODISCARD rain_fn successes() const -> std::size_t {
            return success_;
        }

        RAINY_NODISCARD rain_fn bytes() const -> std::size_t {
            return bytes_;
        }

        RAINY_NODISCARD rain_fn samples() const -> std::size_t {
            return latencies_us_.size() + failures_us_.size();
        }

        /**
         * \lang english
         * @brief Aggregates the collected samples into one result record.
         *
         * \lang simp-chinese
         * @brief 将已收集的样本聚合为一条结果记录。
         */
        rain_fn finalize(const case_metadata &metadata, double elapsed_ms, const resource_sample &start,
                         const resource_sample &end) const -> case_result {
            case_result value;
            value.metadata = metadata;
            value.status = "measured";
            value.first_error = first_error_;
            value.requests = requests();
            value.samples = samples();
            value.success_samples = latencies_us_.size();
            value.failure_samples = failures_us_.size();
            value.verified_bytes = bytes_;
            value.max_body_block_bytes = largest_block_;
            if (!failures_us_.empty()) {
                auto sorted = failures_us_;
                core::algorithm::sort(sorted.begin(), sorted.end());
                value.failure_p50_us = percentile(sorted, 0.50);
                value.failure_p95_us = percentile(sorted, 0.95);
                value.failure_p99_us = percentile(sorted, 0.99);
            }
            value.success = success_;
            value.failed = failed_;
            value.timed_out = timed_out_;
            value.protocol_mismatch = protocol_mismatch_;
            value.content_mismatch = content_mismatch_;
            value.status_mismatch = status_mismatch_;
            value.elapsed_ms = elapsed_ms;
            value.start_resources = start;
            value.end_resources = end;
            if (elapsed_ms > 0.0) {
                value.attempts_per_s = static_cast<double>(value.requests) * 1000.0 / elapsed_ms;
                value.throughput_rps = static_cast<double>(value.success) * 1000.0 / elapsed_ms;
                value.throughput_mib_per_s = static_cast<double>(bytes_) / (1024.0 * 1024.0) * 1000.0 / elapsed_ms;
            }
            if (!latencies_us_.empty()) {
                core::collections::vector<double> sorted = latencies_us_;
                core::algorithm::sort(sorted.begin(), sorted.end());
                value.min_us = sorted.front();
                value.max_us = sorted.back();
                double total = 0.0;
                for (const double latency: sorted) {
                    total += latency;
                }
                value.mean_us = total / static_cast<double>(sorted.size());
                value.p50_us = percentile(sorted, 0.50);
                value.p95_us = percentile(sorted, 0.95);
                value.p99_us = percentile(sorted, 0.99);
            }
            return value;
        }

    private:
        rain_fn record_latency(core::collections::vector<double> &destination) -> void {
            if (pending_us_ >= 0.0) {
                destination.push_back(pending_us_);
                pending_us_ = -1.0;
            }
        }

        rain_fn record_error(std::error_code error) -> void {
            if (first_error_.empty() && error) {
                first_error_ = string{error.message()};
                first_error_ += " (value ";
                first_error_ += to_text(static_cast<std::size_t>(error.value()));
                first_error_ += ")";
            }
        }

        RAINY_NODISCARD static rain_fn percentile(const core::collections::vector<double> &sorted, double fraction) -> double {
            if (sorted.empty()) {
                return 0.0;
            }
            const double rank = fraction * static_cast<double>(sorted.size() - 1);
            const auto lower = static_cast<std::size_t>(rank);
            const auto upper = static_cast<std::size_t>(std::ceil(rank));
            return sorted[lower] + (rank - static_cast<double>(lower)) * (sorted[upper] - sorted[lower]);
        }

        double pending_us_{-1.0};
        std::size_t largest_block_{};
        core::collections::vector<double> latencies_us_;
        core::collections::vector<double> failures_us_;
        string first_error_;
        std::size_t success_{0};
        std::size_t failed_{0};
        std::size_t timed_out_{0};
        std::size_t protocol_mismatch_{0};
        std::size_t content_mismatch_{0};
        std::size_t status_mismatch_{0};
        std::size_t bytes_{0};
    };

    /**
     * \lang english
     * @brief Runs one loopback HTTP server on an operating system assigned port.
     *
     * \lang simp-chinese
     * @brief 在操作系统分配的端口上运行一个本机 HTTP 服务端。
     */
    class loopback_service {
    public:
        explicit loopback_service(server_options options) : service_(utility::move(options)) {
        }

        loopback_service(const loopback_service &) = delete;
        loopback_service &operator=(const loopback_service &) = delete;

        ~loopback_service() {
            stop();
        }

        rain_fn start() -> std::error_code {
            const std::error_code bound = service_.bind({"127.0.0.1", 0});
            if (bound) {
                return bound;
            }
            port_ = service_.local_address().port;
            worker_.start([this] { error_ = service_.serve(); });
            return {};
        }

        rain_fn stop() -> void {
            service_.stop();
            if (worker_.joinable()) {
                worker_.join();
            }
        }

        RAINY_NODISCARD rain_fn url(string_view scheme = "http") const -> string {
            char digits[8];
            const auto converted = core::text::to_chars(digits, digits + sizeof(digits), port_);
            string value{scheme};
            value += "://127.0.0.1:";
            value.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            return value;
        }

        RAINY_NODISCARD rain_fn service() -> server & {
            return service_;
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
     * @brief Stores every measured workload and writes the raw CSV and JSON documents.
     *
     * \lang simp-chinese
     * @brief 保存每个被测负载并写出原始 CSV 与 JSON 文档。
     */
    class result_sink {
    public:
        explicit result_sink(string stem) : stem_(utility::move(stem)) {
        }

        result_sink(const result_sink &) = delete;
        result_sink &operator=(const result_sink &) = delete;

        rain_fn append(const case_result &value) -> void {
            foundation::concurrency::unique_lock lock(mutex_);
            rows_.push_back(value);
            write_csv_row(value);
            write_json();
        }

        RAINY_NODISCARD static rain_fn output_directory() -> string {
            return environment_text("RAINY_NET_BENCH_OUTPUT_DIR", "networking-benchmark-results");
        }

    private:
        RAINY_NODISCARD rain_fn csv_path() const -> string {
            return output_directory() + "/" + stem_ + ".csv";
        }

        RAINY_NODISCARD rain_fn json_path() const -> string {
            return output_directory() + "/" + stem_ + ".json";
        }

        RAINY_NODISCARD static rain_fn csv_escape(const string &value) -> string {
            string escaped;
            escaped.reserve(value.size() + 2);
            escaped += '"';
            for (const char character: value) {
                if (character == '"') {
                    escaped += '"';
                }
                escaped += character;
            }
            escaped += '"';
            return escaped;
        }

        RAINY_NODISCARD static rain_fn json_escape(const string &value) -> string {
            string escaped;
            escaped.reserve(value.size() + 2);
            for (const char character: value) {
                if (character == '"' || character == '\\') {
                    escaped += '\\';
                    escaped += character;
                } else if (character == '\n') {
                    escaped += "\\n";
                } else if (character == '\r') {
                    escaped += "\\r";
                } else if (character == '\t') {
                    escaped += "\\t";
                } else {
                    escaped += character;
                }
            }
            return escaped;
        }

        static rain_fn ensure_directory() -> void {
            std::error_code error;
            std::filesystem::create_directories(output_directory().c_str(), error);
            if (error) {
                throw std::system_error(error);
            }
        }

        rain_fn write_csv_row(const case_result &value) -> void {
            ensure_directory();
            const string path = csv_path();
            const bool needs_header = rows_.size() == 1;
            std::ofstream stream(path.c_str(), needs_header ? std::ios::trunc : std::ios::app);
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            if (needs_header) {
                stream << "attempts_per_s,success_per_s,verified_bytes,success_samples,failure_samples,max_body_block_bytes,"
                          "failure_p50_us,failure_p95_us,failure_p99_us,name,status,protocol,connection_model,payload_kind,payload_"
                          "bytes,concurrency,threads,"
                          "requests,samples,success,failed,timed_out,protocol_mismatch,content_mismatch,"
                          "status_mismatch,elapsed_ms,throughput_rps,throughput_mib_per_s,p50_us,p95_us,p99_us,"
                          "min_us,max_us,mean_us,cpu_user_ms,cpu_system_ms,process_peak_rss_bytes,working_set_bytes,"
                          "os,compiler,build_type,cxx_standard,compression,http3,first_error,notes\n";
            }
            const environment_info info = describe_environment();
            stream << format_double(value.attempts_per_s, 6) << ',' << format_double(value.throughput_rps, 6) << ','
                   << value.verified_bytes << ',' << value.success_samples << ',' << value.failure_samples << ','
                   << value.max_body_block_bytes << ','
                   << (value.failure_samples ? format_double(value.failure_p50_us) : string{"N/A"}) << ','
                   << (value.failure_samples ? format_double(value.failure_p95_us) : string{"N/A"}) << ','
                   << (value.failure_samples ? format_double(value.failure_p99_us) : string{"N/A"}) << ','
                   << csv_escape(value.metadata.name) << ',' << csv_escape(value.status) << ',' << csv_escape(value.metadata.protocol)
                   << ',' << csv_escape(value.metadata.connection_model) << ',' << csv_escape(value.metadata.payload_kind) << ','
                   << value.metadata.payload_bytes << ',' << value.metadata.concurrency << ',' << value.metadata.threads << ','
                   << value.requests << ',' << value.samples << ',' << value.success << ',' << value.failed << ',' << value.timed_out
                   << ',' << value.protocol_mismatch << ',' << value.content_mismatch << ',' << value.status_mismatch << ','
                   << format_double(value.elapsed_ms) << ',' << format_double(value.throughput_rps) << ','
                   << format_double(value.throughput_mib_per_s) << ','
                   << (value.success_samples ? format_double(value.p50_us) : string{"N/A"}) << ','
                   << (value.success_samples ? format_double(value.p95_us) : string{"N/A"}) << ','
                   << (value.success_samples ? format_double(value.p99_us) : string{"N/A"}) << ','
                   << (value.success_samples ? format_double(value.min_us) : string{"N/A"}) << ','
                   << (value.success_samples ? format_double(value.max_us) : string{"N/A"}) << ','
                   << (value.success_samples ? format_double(value.mean_us) : string{"N/A"}) << ','
                   << format_double(value.end_resources.user_cpu_ms - value.start_resources.user_cpu_ms) << ','
                   << format_double(value.end_resources.system_cpu_ms - value.start_resources.system_cpu_ms) << ','
                   << value.end_resources.peak_rss_bytes << ',' << value.end_resources.working_set_bytes << ',' << csv_escape(info.os)
                   << ',' << csv_escape(info.compiler) << ',' << csv_escape(info.build_type) << ',' << csv_escape(info.cxx_standard)
                   << ',' << csv_escape(info.compression) << ',' << csv_escape(info.http3) << ',' << csv_escape(value.first_error)
                   << ',' << csv_escape(value.metadata.notes) << '\n';
        }

        rain_fn write_json() -> void {
            ensure_directory();
            std::ofstream stream(json_path().c_str(), std::ios::trunc);
            stream.exceptions(std::ios::badbit | std::ios::failbit);
            const environment_info info = describe_environment();
            stream << "{\n";
            stream << "  \"environment\": {\n";
            stream << "    \"os\": \"" << json_escape(info.os) << "\",\n";
            stream << "    \"compiler\": \"" << json_escape(info.compiler) << "\",\n";
            stream << "    \"build_type\": \"" << json_escape(info.build_type) << "\",\n";
            stream << "    \"cxx_standard\": \"" << json_escape(info.cxx_standard) << "\",\n";
            stream << "    \"compression\": \"" << json_escape(info.compression) << "\",\n";
            stream << "    \"http3\": \"" << json_escape(info.http3) << "\"\n";
            stream << "  },\n";
            stream << "  \"units\": {\n";
            stream << "    \"elapsed\": \"milliseconds\",\n";
            stream << "    \"throughput_rps\": \"successful operations per second\",\n";
            stream << "    \"throughput_mib_per_s\": \"mebibytes per second\",\n";
            stream << "    \"latency\": \"microseconds\",\n";
            stream << "    \"cpu\": \"milliseconds\",\n";
            stream << "    \"memory\": \"bytes\"\n";
            stream << "  },\n";
            stream << "  \"cases\": [\n";
            for (std::size_t index = 0; index < rows_.size(); ++index) {
                const case_result &value = rows_[index];
                stream << "    {\n";
                stream << "      \"attempts_per_s\": " << format_double(value.attempts_per_s, 6) << ",\n";
                stream << "      \"success_per_s\": " << format_double(value.throughput_rps, 6) << ",\n";
                stream << "      \"verified_bytes\": " << value.verified_bytes << ",\n";
                stream << "      \"success_samples\": " << value.success_samples << ",\n";
                stream << "      \"failure_samples\": " << value.failure_samples << ",\n";
                stream << "      \"max_body_block_bytes\": " << value.max_body_block_bytes << ",\n";
                stream << "      \"failure_p50_us\": "
                       << (value.failure_samples ? format_double(value.failure_p50_us) : string{"null"}) << ",\n";
                stream << "      \"failure_p95_us\": "
                       << (value.failure_samples ? format_double(value.failure_p95_us) : string{"null"}) << ",\n";
                stream << "      \"failure_p99_us\": "
                       << (value.failure_samples ? format_double(value.failure_p99_us) : string{"null"}) << ",\n";
                stream << "      \"name\": \"" << json_escape(value.metadata.name) << "\",\n";
                stream << "      \"status\": \"" << json_escape(value.status) << "\",\n";
                stream << "      \"protocol\": \"" << json_escape(value.metadata.protocol) << "\",\n";
                stream << "      \"connection_model\": \"" << json_escape(value.metadata.connection_model) << "\",\n";
                stream << "      \"payload_kind\": \"" << json_escape(value.metadata.payload_kind) << "\",\n";
                stream << "      \"payload_bytes\": " << value.metadata.payload_bytes << ",\n";
                stream << "      \"concurrency\": " << value.metadata.concurrency << ",\n";
                stream << "      \"threads\": " << value.metadata.threads << ",\n";
                stream << "      \"requests\": " << value.requests << ",\n";
                stream << "      \"samples\": " << value.samples << ",\n";
                stream << "      \"success\": " << value.success << ",\n";
                stream << "      \"failed\": " << value.failed << ",\n";
                stream << "      \"timed_out\": " << value.timed_out << ",\n";
                stream << "      \"protocol_mismatch\": " << value.protocol_mismatch << ",\n";
                stream << "      \"content_mismatch\": " << value.content_mismatch << ",\n";
                stream << "      \"status_mismatch\": " << value.status_mismatch << ",\n";
                stream << "      \"elapsed_ms\": " << format_double(value.elapsed_ms) << ",\n";
                stream << "      \"throughput_rps\": " << format_double(value.throughput_rps) << ",\n";
                stream << "      \"throughput_mib_per_s\": " << format_double(value.throughput_mib_per_s) << ",\n";
                stream << "      \"p50_us\": " << (value.success_samples ? format_double(value.p50_us) : string{"null"}) << ",\n";
                stream << "      \"p95_us\": " << (value.success_samples ? format_double(value.p95_us) : string{"null"}) << ",\n";
                stream << "      \"p99_us\": " << (value.success_samples ? format_double(value.p99_us) : string{"null"}) << ",\n";
                stream << "      \"min_us\": " << (value.success_samples ? format_double(value.min_us) : string{"null"}) << ",\n";
                stream << "      \"max_us\": " << (value.success_samples ? format_double(value.max_us) : string{"null"}) << ",\n";
                stream << "      \"mean_us\": " << (value.success_samples ? format_double(value.mean_us) : string{"null"}) << ",\n";
                stream << "      \"cpu_user_ms\": "
                       << format_double(value.end_resources.user_cpu_ms - value.start_resources.user_cpu_ms) << ",\n";
                stream << "      \"cpu_system_ms\": "
                       << format_double(value.end_resources.system_cpu_ms - value.start_resources.system_cpu_ms) << ",\n";
                stream << "      \"process_peak_rss_bytes\": " << value.end_resources.peak_rss_bytes << ",\n";
                stream << "      \"working_set_bytes\": " << value.end_resources.working_set_bytes << ",\n";
                stream << "      \"first_error\": \"" << json_escape(value.first_error) << "\",\n";
                stream << "      \"notes\": \"" << json_escape(value.metadata.notes) << "\"\n";
                stream << "    }" << (index + 1 == rows_.size() ? "" : ",") << "\n";
            }
            stream << "  ]\n";
            stream << "}\n";
        }

        foundation::concurrency::mutex mutex_;
        core::collections::vector<case_result> rows_;
        string stem_;
    };

    /**
     * \lang english
     * @brief Returns the process wide result sink of the HTTP benchmarks.
     *
     * \lang simp-chinese
     * @brief 返回 HTTP benchmark 的进程级结果收集器。
     */
    inline rain_fn shared_results() -> result_sink & {
        static result_sink sink{"http_benchmark_raw"};
        return sink;
    }

    /**
     * \lang english
     * @brief Records a warm up phase as its own row in the raw result files.
     *
     * \lang simp-chinese
     * @brief 把预热阶段作为独立的一行写入原始结果文件。
     */
    inline rain_fn publish_warmup(result_sink &sink, const case_metadata &metadata, const sample_collector &collector,
                                  double elapsed_ms, const resource_sample &before, const resource_sample &after,
                                  const string &suffix = "/warmup") -> void {
        case_metadata warmup_metadata = metadata;
        warmup_metadata.name = metadata.name + suffix;
        case_result value = collector.finalize(warmup_metadata, elapsed_ms, before, after);
        value.status = "warmup";
        sink.append(value);
    }

    /**
     * \lang english
     * @brief Records one measured workload and publishes its counters to the benchmark report.
     *
     * \lang simp-chinese
     * @brief 记录一个被测负载，并把计数发布到 benchmark 报告。
     */
    inline rain_fn publish_counters(benchmark::State &state, const case_result &value) -> void;

    inline rain_fn publish(benchmark::State &state, const case_result &value) -> void {
        shared_results().append(value);
        publish_counters(state, value);
    }

    inline rain_fn publish_counters(benchmark::State &state, const case_result &value) -> void {
        state.counters["requests"] = static_cast<double>(value.requests);
        state.counters["success"] = static_cast<double>(value.success);
        state.counters["failed"] = static_cast<double>(value.failed);
        state.counters["timed_out"] = static_cast<double>(value.timed_out);
        state.counters["protocol_mismatch"] = static_cast<double>(value.protocol_mismatch);
        state.counters["content_mismatch"] = static_cast<double>(value.content_mismatch);
        state.counters["throughput_rps"] = value.throughput_rps;
        state.counters["throughput_mib_s"] = value.throughput_mib_per_s;
        state.counters["attempts_per_s"] = value.attempts_per_s;
        state.counters["success_per_s"] = value.throughput_rps;
        state.counters["status_mismatch"] = static_cast<double>(value.status_mismatch);
        state.counters["success_samples"] = static_cast<double>(value.success_samples);
        state.counters["failure_samples"] = static_cast<double>(value.failure_samples);
        if (value.failure_samples) {
            state.counters["failure_p50_us"] = value.failure_p50_us;
            state.counters["failure_p95_us"] = value.failure_p95_us;
            state.counters["failure_p99_us"] = value.failure_p99_us;
        }
        if (value.success_samples) {
            state.counters["p50_us"] = value.p50_us;
            state.counters["p95_us"] = value.p95_us;
            state.counters["p99_us"] = value.p99_us;
        }
        state.counters["process_peak_rss_bytes"] = static_cast<double>(value.end_resources.peak_rss_bytes);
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
     * @brief Converts a protocol policy to the version a response must report.
     *
     * \lang simp-chinese
     * @brief 将协议策略转换为响应必须报告的版本。
     */
    inline rain_fn expected_version(protocol_policy policy) -> http_version {
        switch (policy) {
            case protocol_policy::http_2_only:
                return http_version::http_2;
            case protocol_policy::http_3_only:
                return http_version::http_3;
            case protocol_policy::http_1_1_only:
            case protocol_policy::automatic:
            default:
                return http_version::http_1_1;
        }
    }

    /**
     * \lang english
     * @brief Converts a protocol policy to its stable result file spelling.
     *
     * \lang simp-chinese
     * @brief 将协议策略转换为结果文件中稳定的拼写。
     */
    inline rain_fn protocol_name(protocol_policy policy) -> string {
        switch (policy) {
            case protocol_policy::http_2_only:
                return "h2";
            case protocol_policy::http_3_only:
                return "h3";
            case protocol_policy::http_1_1_only:
                return "h1";
            case protocol_policy::automatic:
            default:
                return "auto";
        }
    }

    /**
     * \lang english
     * @brief Checks one buffered response and updates the matching outcome counters.
     *
     * \lang simp-chinese
     * @brief 校验一个缓冲响应并更新对应的结果计数。
     */
    inline rain_fn matches_pattern(string_view bytes, std::size_t offset) -> bool {
        for (std::size_t index = 0; index < bytes.size(); ++index) {
            if (bytes[index] != pattern_byte(offset + index)) {
                return false;
            }
        }
        return true;
    }

    inline rain_fn verify_response(const result &reply, http_version version, const string &expected_body, sample_collector &collector)
        -> void {
        if (!reply) {
            if (reply.error() == std::errc::timed_out) {
                collector.add_timeout(reply.error());
            } else {
                collector.add_failure(reply.error());
            }
            return;
        }
        if (reply->status() != http_code::ok) {
            collector.add_status_mismatch();
            return;
        }
        if (reply->version() != version) {
            collector.add_protocol_mismatch();
            return;
        }
        if (reply->body() != expected_body) {
            collector.add_content_mismatch();
            return;
        }
        collector.add_success();
        collector.add_bytes(reply->body().size());
    }
}

#endif
