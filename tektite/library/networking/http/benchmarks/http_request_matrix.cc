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
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/networking/http/benchmarks/http_benchmark_support.hpp>

namespace rainy::networking::http::benchmarks::implements {
    using benchmarks::case_metadata;
    using benchmarks::case_result;
    using benchmarks::loopback_service;
    using benchmarks::sample_collector;
    using benchmarks::string;

    /**
     * @brief Describes one request matrix workload.
     */
    struct matrix_case {
        protocol_policy protocol{protocol_policy::http_1_1_only};
        bool shared_client{false};
        unsigned concurrency{1};
        std::size_t payload_bytes{1024};
    };

    /**
     * @brief Holds everything one worker thread needs to issue requests.
     */
    struct worker_context {
        const matrix_case *config{nullptr};
        const string *url{nullptr};
        const string *payload{nullptr};
        client *shared{nullptr};
        client_options options{};
        http_version expected{http_version::http_1_1};
        std::size_t requests{0};
        std::size_t warmup_requests{0};
        core::concurrency::atomic<unsigned> *ready{nullptr};
        core::concurrency::atomic<bool> *go{nullptr};
        core::concurrency::atomic<bool> *cancel{nullptr};
        sample_collector warmup_collector;
        sample_collector collector;
    };

    rain_fn issue_request(client &agent, worker_context &context, sample_collector &collector) -> void {
        const auto begin = std::chrono::steady_clock::now();
        const auto reply = agent.get("/payload");
        const auto end = std::chrono::steady_clock::now();
        collector.add_latency(end - begin);
        benchmarks::verify_response(reply, context.expected, *context.payload, collector);
    }

    rain_fn run_worker(worker_context &context) -> void {
        if (context.shared != nullptr) {
            for (std::size_t index = 0; index < context.warmup_requests; ++index) {
                issue_request(*context.shared, context, context.warmup_collector);
            }
            context.ready->fetch_add(1);
            while (!context.go->load()) {
                foundation::concurrency::this_thread::yield();
            }
            for (std::size_t index = 0; index < context.requests && !context.cancel->load(); ++index) {
                issue_request(*context.shared, context, context.collector);
            }
            return;
        }
        client agent(*context.url, context.options);
        for (std::size_t index = 0; index < context.warmup_requests; ++index) {
            issue_request(agent, context, context.warmup_collector);
        }
        context.ready->fetch_add(1);
        while (!context.go->load()) {
            foundation::concurrency::this_thread::yield();
        }
        for (std::size_t index = 0; index < context.requests && !context.cancel->load(); ++index) {
            issue_request(agent, context, context.collector);
        }
    }

    rain_fn warmup(const string &url, const client_options &options, const string &payload, http_version expected,
                   std::size_t requests, sample_collector &collector) -> void {
        client agent(url, options);
        for (std::size_t index = 0; index < requests; ++index) {
            const auto begin = std::chrono::steady_clock::now();
            const auto reply = agent.get("/payload");
            const auto end = std::chrono::steady_clock::now();
            collector.add_latency(end - begin);
            benchmarks::verify_response(reply, expected, payload, collector);
        }
    }

    rain_fn describe(const matrix_case &config) -> case_metadata {
        case_metadata metadata;
        metadata.protocol = benchmarks::protocol_name(config.protocol);
        metadata.connection_model = config.shared_client ? "shared-client" : "per-thread-client";
        metadata.payload_kind = "fixed-compressible";
        metadata.payload_bytes = config.payload_bytes;
        metadata.concurrency = config.concurrency;
        metadata.threads = config.concurrency;
        metadata.name = (config.payload_bytes == 64 ? "http/fixed_overhead/" : "http/matrix/") + metadata.protocol + "/c" +
                        benchmarks::to_text(config.concurrency) + "/" + benchmarks::to_text(config.payload_bytes) + "B";
        return metadata;
    }

    rain_fn run_matrix_case(benchmark::State &state, const matrix_case &config) -> void {
        const std::size_t total_requests = benchmarks::environment_size("RAINY_NET_BENCH_TOTAL_REQUESTS", 2000);
        const std::size_t warmup_requests = benchmarks::environment_size("RAINY_NET_BENCH_WARMUP", 32);
        const std::size_t timeout_ms = benchmarks::environment_size("RAINY_NET_BENCH_TIMEOUT_MS", 10000);

        case_metadata metadata = describe(config);

        const string payload = benchmarks::make_payload(config.payload_bytes, true);

        server_options server_config;
        server_config.protocol = config.protocol;
        if (total_requests < config.concurrency) {
            benchmarks::publish_error(state, metadata, "total requests must cover all workers");
            return;
        }
        const auto initial_window = benchmarks::environment_size("RAINY_NET_BENCH_WINDOW_BYTES", 65535);
        core::concurrency::atomic<unsigned> peak_streams{0};
        core::concurrency::atomic<bool> measuring{false};
        loopback_service service(server_config);
        service.service().get("/payload", [&](const request &) {
            if (config.shared_client && measuring.load()) {
                const auto active = static_cast<unsigned>(service.service().http2_snapshot().active_streams);
                auto previous = peak_streams.load();
                while (active > previous && !peak_streams.compare_exchange_weak(previous, active)) {
                }
            }
            return response{}.body(payload);
        });
        const std::error_code started = service.start();
        if (started) {
            benchmarks::publish_error(state, metadata, "server failed to start: " + started.message());
            return;
        }

        const string url = service.url();
        client_options options;
        options.protocol = config.protocol;
        options.http2.initial_window_size = static_cast<std::uint32_t>(initial_window);
        options.timeout = std::chrono::milliseconds{static_cast<long long>(timeout_ms)};
        const http_version expected = benchmarks::expected_version(config.protocol);

        const auto warmup_begin = std::chrono::steady_clock::now();
        const auto warmup_resources = benchmarks::read_resources();
        sample_collector warmup_collector;
        warmup(url, options, payload, expected, warmup_requests, warmup_collector);
        const auto warmup_end = std::chrono::steady_clock::now();
        benchmarks::publish_warmup(benchmarks::shared_results(), metadata, warmup_collector,
                                   std::chrono::duration<double, std::milli>(warmup_end - warmup_begin).count(), warmup_resources,
                                   benchmarks::read_resources());

        const std::size_t per_worker = total_requests / config.concurrency;
        const std::size_t worker_warmup = benchmarks::environment_size("RAINY_NET_BENCH_WORKER_WARMUP", 8);

        core::concurrency::atomic<unsigned> ready{0};
        core::concurrency::atomic<bool> go{false};
        core::concurrency::atomic<bool> cancel{false};

        core::collections::vector<worker_context> contexts;
        contexts.reserve(config.concurrency);
        for (unsigned index = 0; index < config.concurrency; ++index) {
            worker_context context;
            context.config = &config;
            context.url = &url;
            context.payload = &payload;
            context.options = options;
            context.expected = expected;
            context.requests = per_worker + (index < total_requests % config.concurrency ? 1u : 0u);
            context.warmup_requests = worker_warmup;
            context.ready = &ready;
            context.go = &go;
            context.cancel = &cancel;
            contexts.push_back(context);
        }

        client shared_agent(url, options);
        if (config.shared_client) {
            for (auto &context: contexts) {
                context.shared = &shared_agent;
            }
        }

        case_result measured;
        for (auto _: state) {
            ready.store(0);
            go.store(false);

            const auto spawn_begin = std::chrono::steady_clock::now();
            const auto spawn_resources = benchmarks::read_resources();

            core::collections::vector<foundation::concurrency::thread> workers;
            workers.reserve(config.concurrency);
            for (unsigned index = 0; index < config.concurrency; ++index) {
                workers.emplace_back(foundation::concurrency::thread::policy::auto_join,
                                     [&contexts, index] { run_worker(contexts[index]); });
            }

            const auto gate_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{60};
            while (ready.load() != config.concurrency && std::chrono::steady_clock::now() < gate_deadline) {
                foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
            cancel.store(ready.load() != config.concurrency);
            measuring.store(!cancel.load());
            const auto gate_open = std::chrono::steady_clock::now();

            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            go.store(true);
            for (auto &worker: workers) {
                worker.join();
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();

            sample_collector merged;
            sample_collector warmup_merged;
            for (const auto &context: contexts) {
                merged.merge(context.collector);
                warmup_merged.merge(context.warmup_collector);
            }
            for (auto &context: contexts) {
                context.collector = sample_collector{};
                context.warmup_collector = sample_collector{};
            }

            benchmarks::publish_warmup(benchmarks::shared_results(), metadata, warmup_merged,
                                       std::chrono::duration<double, std::milli>(gate_open - spawn_begin).count(), spawn_resources,
                                       resources_before, "/worker-warmup");

            if (cancel.load() || warmup_collector.requests() != warmup_requests ||
                warmup_merged.requests() != worker_warmup * config.concurrency ||
                warmup_collector.successes() != warmup_collector.requests() || warmup_merged.successes() != warmup_merged.requests()) {
                benchmarks::publish_error(state, metadata, "worker gate timed out or warmup failed");
                return;
            }
            if (config.shared_client) {
                const auto stats = shared_agent.http2_snapshot();
                metadata.notes = "handler_sampled_peak_streams=" + benchmarks::to_text(peak_streams.load()) +
                                 "; active_connections=" + benchmarks::to_text(stats.active_connections) +
                                 "; initial_window=" + benchmarks::to_text(initial_window);
                state.counters["handler_sampled_peak_streams"] = peak_streams.load();
            }
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = merged.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }

        benchmarks::publish(state, measured);
    }

    rain_fn register_matrix_benchmarks() -> void {
        const protocol_policy policies[] = {protocol_policy::http_1_1_only, protocol_policy::http_2_only};
        const unsigned concurrencies[] = {1, 4, 16, 32};
        const std::size_t payload_sizes[] = {1024, 64u * 1024u};
        for (const protocol_policy policy: policies) {
            const bool shared = policy == protocol_policy::http_2_only;
            for (const unsigned concurrency: concurrencies) {
                for (const std::size_t payload_bytes: payload_sizes) {
                    matrix_case config;
                    config.protocol = policy;
                    config.shared_client = shared;
                    config.concurrency = concurrency;
                    config.payload_bytes = payload_bytes;
                    const string name = describe(config).name;
                    benchmark::RegisterBenchmark(name.c_str(), [config](benchmark::State &state) { run_matrix_case(state, config); })
                        ->Iterations(1)
                        ->UseManualTime()
                        ->Unit(benchmark::kMillisecond);
                }
            }
        }
        for (const protocol_policy policy: policies) {
            matrix_case config;
            config.protocol = policy;
            config.shared_client = policy == protocol_policy::http_2_only;
            config.concurrency = 1;
            config.payload_bytes = 64;
            const string name = describe(config).name;
            benchmark::RegisterBenchmark(name.c_str(), [config](benchmark::State &state) { run_matrix_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);
        }
    }

    struct matrix_registrar {
        matrix_registrar() {
            register_matrix_benchmarks();
        }
    };

    matrix_registrar http_request_matrix_registration;
}
