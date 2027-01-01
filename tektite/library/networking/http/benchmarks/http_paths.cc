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
#include <rainy/networking/http/benchmarks/http_benchmark_support.hpp>
#include <rainy/networking/http/implements/compression.hpp>
#if RAINY_USING_WINDOWS
#include <iphlpapi.h>
#endif

namespace rainy::networking::http::benchmarks::implements {
    using benchmarks::case_metadata;
    using benchmarks::case_result;
    using benchmarks::loopback_service;
    using benchmarks::sample_collector;
    using benchmarks::string;

    /**
     * @brief Selects one measured path of the HTTP library.
     */
    enum class path_mode {
        sync_requests,
        async_requests,
        tls_reuse,
        tls_no_reuse,
        gzip_compare,
        streaming_download,
        buffered_download,
        idle_connections
    };

    /**
     * @brief Describes one HTTP path workload.
     */
    struct path_case {
        path_mode mode{path_mode::sync_requests};
        protocol_policy protocol{protocol_policy::http_1_1_only};
        bool compressible{true};
        bool compression{false};
        std::size_t payload_bytes{1024};
        string name;
    };

    rain_fn request_for(string_view path) -> request {
        request_target target;
        target.path(path);
        return request{"GET", utility::move(target)};
    }

    rain_fn make_stream_source(std::size_t total) -> body_source {
        return [remaining = total, offset = std::size_t{0}](string &output, std::size_t maximum) mutable -> std::error_code {
            const std::size_t count = maximum < remaining ? maximum : remaining;
            output.resize(count);
            for (std::size_t index = 0; index < count; ++index) {
                output[index] = benchmarks::pattern_byte(offset + index);
            }
            offset += count;
            remaining -= count;
            return {};
        };
    }

    rain_fn describe(const path_case &config) -> case_metadata {
        case_metadata metadata;
        metadata.name = config.name;
        metadata.protocol = benchmarks::protocol_name(config.protocol);
        metadata.payload_bytes = config.payload_bytes;
        metadata.concurrency = 1;
        metadata.threads = 1;
        metadata.payload_kind = config.compressible ? "compressible" : "incompressible";
        switch (config.mode) {
            case path_mode::sync_requests:
                metadata.connection_model = "single-client";
                break;
            case path_mode::async_requests:
                metadata.connection_model = "single-client-async";
                break;
            case path_mode::tls_reuse:
                metadata.connection_model = "single-client-tls";
                break;
            case path_mode::tls_no_reuse:
                metadata.connection_model = "new-client-per-request-tls";
                break;
            case path_mode::gzip_compare:
                metadata.connection_model = config.compression ? "server-gzip-on" : "server-gzip-off";
                break;
            case path_mode::streaming_download:
                metadata.connection_model = "streaming-source";
                metadata.notes = "content verified incrementally inside the timed window";
                break;
            case path_mode::buffered_download:
                metadata.connection_model = "buffered-body";
                metadata.notes = "content verified on same response inside the timed window";
                break;
            case path_mode::idle_connections:
            default:
                metadata.connection_model = "idle-connections";
                break;
        }
        return metadata;
    }

    rain_fn measure_sync(benchmark::State &state, const path_case &config, const string &url, const string &payload,
                         const client_options &options, case_metadata metadata) -> void {
        const std::size_t total_requests = benchmarks::environment_size("RAINY_NET_BENCH_TOTAL_REQUESTS", 2000);
        const std::size_t warmup_requests = benchmarks::environment_size("RAINY_NET_BENCH_WARMUP", 32);
        client agent(url, options);
        const http_version expected = benchmarks::expected_version(config.protocol);

        const auto warmup_begin = std::chrono::steady_clock::now();
        const auto warmup_resources = benchmarks::read_resources();
        sample_collector warmup_collector;
        for (std::size_t index = 0; index < warmup_requests; ++index) {
            const auto request_begin = std::chrono::steady_clock::now();
            const auto reply = agent.get("/payload");
            const auto request_end = std::chrono::steady_clock::now();
            warmup_collector.add_latency(request_end - request_begin);
            benchmarks::verify_response(reply, expected, payload, warmup_collector);
        }
        const auto warmup_end = std::chrono::steady_clock::now();
        benchmarks::publish_warmup(benchmarks::shared_results(), metadata, warmup_collector,
                                   std::chrono::duration<double, std::milli>(warmup_end - warmup_begin).count(), warmup_resources,
                                   benchmarks::read_resources());

        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            for (std::size_t index = 0; index < total_requests; ++index) {
                const auto request_begin = std::chrono::steady_clock::now();
                const auto reply = agent.get("/payload");
                const auto request_end = std::chrono::steady_clock::now();
                collector.add_latency(request_end - request_begin);
                benchmarks::verify_response(reply, expected, payload, collector);
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }
        benchmarks::publish(state, measured);
    }

#if RAINY_HAS_CXX20
    rain_fn steady_ticks() -> std::int64_t {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    rain_fn issue_async_window(client &agent, std::size_t count, std::size_t window, http_version expected, const string &payload,
                               sample_collector &collector) -> void {
        struct completion {
            std::int64_t elapsed;
            result reply;
        };
        core::collections::vector<foundation::coroutine::promise<completion>> pending;
        pending.reserve(window);
        for (std::size_t index = 0; index < count; ++index) {
            const auto issued = steady_ticks();
            pending.push_back(agent.async_get("/payload")
                                  .then([issued](const result &reply) { return completion{steady_ticks() - issued, reply}; },
                                        foundation::coroutine::inline_executor()));
            if (pending.size() == window || index + 1 == count) {
                for (auto &operation: pending) {
                    try {
                        const auto done = operation.get();
                        collector.add_latency(std::chrono::nanoseconds{done.elapsed});
                        benchmarks::verify_response(done.reply, expected, payload, collector);
                    } catch (const std::exception &) {
                        collector.add_failure(std::make_error_code(std::errc::io_error));
                    }
                }
                pending.clear();
            }
        }
    }

    rain_fn measure_async(benchmark::State &state, const path_case &config, const string &url, const string &payload,
                          const client_options &options, case_metadata metadata) -> void {
        const std::size_t total_requests = benchmarks::environment_size("RAINY_NET_BENCH_TOTAL_REQUESTS", 2000);
        const std::size_t warmup_requests = benchmarks::environment_size("RAINY_NET_BENCH_WARMUP", 32);
        const std::size_t window = benchmarks::environment_size("RAINY_NET_BENCH_ASYNC_WINDOW", 16);
        if (!window || !total_requests) {
            benchmarks::publish_error(state, metadata, "async window and total requests must be positive");
            return;
        }
        metadata.concurrency = static_cast<unsigned>((core::algorithm::min)(window, total_requests));
        metadata.notes = "batched async; latency at inline completion";
        client agent(url, options);
        const http_version expected = benchmarks::expected_version(config.protocol);

        const auto warmup_begin = std::chrono::steady_clock::now();
        const auto warmup_resources = benchmarks::read_resources();
        sample_collector warmup_collector;
        issue_async_window(agent, warmup_requests, window, expected, payload, warmup_collector);
        const auto warmup_end = std::chrono::steady_clock::now();
        benchmarks::publish_warmup(benchmarks::shared_results(), metadata, warmup_collector,
                                   std::chrono::duration<double, std::milli>(warmup_end - warmup_begin).count(), warmup_resources,
                                   benchmarks::read_resources());

        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            issue_async_window(agent, total_requests, window, expected, payload, collector);
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }
        benchmarks::publish(state, measured);
    }
#endif

    // Sample the actual client-side loopback tuple, outside request latency.
    rain_fn tls_peer_port(std::uint16_t port) -> unsigned {
#if RAINY_USING_WINDOWS
        DWORD size = 0;
        core::collections::vector<unsigned char> buffer;
        for (unsigned retry = 0; retry < 3; ++retry) {
            auto *table = reinterpret_cast<PMIB_TCPTABLE>(buffer.empty() ? nullptr : buffer.data());
            const auto error = GetTcpTable(table, &size, FALSE);
            if (error == ERROR_INSUFFICIENT_BUFFER) {
                buffer.resize(size);
                continue;
            }
            if (error != NO_ERROR || !table) {
                break;
            }
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const auto &row = table->table[i];
                if (row.dwState == MIB_TCP_STATE_ESTAB && row.dwRemoteAddr == 0x0100007fu && row.dwLocalAddr == row.dwRemoteAddr &&
                    ((row.dwRemotePort >> 8) | ((row.dwRemotePort & 255u) << 8)) == port) {
                    return ((row.dwLocalPort >> 8) | ((row.dwLocalPort & 255u) << 8));
                }
            }
        }
#else
        static_cast<void>(port);
#endif
        return 0;
    }

    rain_fn issue_tls_requests(client &reusable, const path_case &config, const string &url, const client_options &options,
                               const string &payload, http_version expected, std::size_t count, sample_collector &collector,
                               std::uint16_t port, unsigned &first, unsigned &last) -> void {
        for (std::size_t index = 0; index < count; ++index) {
            const auto begin = std::chrono::steady_clock::now();
            const auto issue = [&](client &agent) {
                const auto reply = agent.get("/payload");
                collector.add_latency(std::chrono::steady_clock::now() - begin);
                benchmarks::verify_response(reply, expected, payload, collector);
                if (port && (index == 0 || index + 1 == count)) {
                    last = tls_peer_port(port);
                    if (index == 0) {
                        first = last;
                    }
                }
            };
            if (config.mode == path_mode::tls_reuse) {
                issue(reusable);
            } else {
                client agent(url, options);
                issue(agent);
            }
        }
    }

    rain_fn measure_tls(benchmark::State &state, const path_case &config, const string &url, const string &payload,
                        const client_options &options, case_metadata metadata, std::uint16_t port) -> void {
        const std::size_t total_requests = benchmarks::environment_size("RAINY_NET_BENCH_TOTAL_REQUESTS", 500);
        const std::size_t warmup_requests = benchmarks::environment_size("RAINY_NET_BENCH_WARMUP", 32);
        const http_version expected = benchmarks::expected_version(config.protocol);

        client reusable(url, options);
        unsigned first = 0;
        unsigned last = 0;
        const auto warmup_begin = std::chrono::steady_clock::now();
        const auto warmup_resources = benchmarks::read_resources();
        sample_collector warmup_collector;
        issue_tls_requests(reusable, config, url, options, payload, expected, warmup_requests, warmup_collector, 0, first, last);
        const auto warmup_end = std::chrono::steady_clock::now();
        benchmarks::publish_warmup(benchmarks::shared_results(), metadata, warmup_collector,
                                   std::chrono::duration<double, std::milli>(warmup_end - warmup_begin).count(), warmup_resources,
                                   benchmarks::read_resources());

        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            issue_tls_requests(reusable, config, url, options, payload, expected, total_requests, collector, port, first, last);
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            metadata.notes = "sampled client ports first/last=" + benchmarks::to_text(first) + "/" + benchmarks::to_text(last);
#if RAINY_USING_WINDOWS
            if (total_requests > 1 && (!first || !last || ((first == last) != (config.mode == path_mode::tls_reuse)))) {
                benchmarks::publish_error(state, metadata, "TLS connection reuse verification failed: " + metadata.notes);
                return;
            }
#else
            metadata.notes += "; tuple sampling unavailable";
#endif
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }
        benchmarks::publish(state, measured);
    }

    rain_fn measure_gzip(benchmark::State &state, const path_case &config, const string &url, const string &payload,
                         const client_options &options, case_metadata metadata) -> void {
        const std::size_t total_requests = benchmarks::environment_size("RAINY_NET_BENCH_TOTAL_REQUESTS", 1000);
        const std::size_t warmup_requests = benchmarks::environment_size("RAINY_NET_BENCH_WARMUP", 32);
        const http_version expected = benchmarks::expected_version(config.protocol);

        metadata.notes = "explicit Accept-Encoding: gzip; raw Content-Encoding and decoded body checked per response";
        header_fields headers;
        headers.push_back({"Accept-Encoding", "gzip"});
        auto issue = [&](client &agent, sample_collector &collector) {
            const auto begin = std::chrono::steady_clock::now();
            const auto reply = agent.get("/payload", headers);
            const auto finish = [&] { collector.add_latency(std::chrono::steady_clock::now() - begin); };
            if (!reply || reply->status() != http_code::ok || reply->version() != expected) {
                finish();
                benchmarks::verify_response(reply, expected, payload, collector);
                return;
            }
            const auto encoding = benchmarks::response_header(*reply, "Content-Encoding");
            bool valid = encoding.empty() && !config.compression && reply->body() == payload;
#if RAINY_HAS_COMPRESSION
            if (config.compression && http::implements::response_uses_single_gzip(*reply)) {
                http::implements::inflate_stream decoder(http::implements::gzip_window_bits);
                std::size_t total = 0;
                std::size_t offset = 0;
                body_sink check = [&](string_view chunk) -> std::error_code {
                    if (chunk.size() > payload.size() - offset || string_view{payload}.substr(offset, chunk.size()) != chunk) {
                        return std::make_error_code(std::errc::illegal_byte_sequence);
                    }
                    offset += chunk.size();
                    return {};
                };
                valid = !decoder.write(reply->body(), check, payload.size(), total) && !decoder.finish(check, payload.size(), total) &&
                        offset == payload.size();
            }
#endif
            finish();
            if (config.compression ? !benchmarks::equals_ignore_case(encoding, "gzip") : !encoding.empty()) {
                collector.add_protocol_mismatch();
            } else if (!valid) {
                collector.add_content_mismatch();
            } else {
                collector.add_success();
                collector.add_bytes(payload.size());
                collector.observe_block(reply->body().size());
            }
        };

        client agent(url, options);
        const auto warmup_begin = std::chrono::steady_clock::now();
        const auto warmup_resources = benchmarks::read_resources();
        sample_collector warmup_collector;
        for (std::size_t index = 0; index < warmup_requests; ++index) {
            issue(agent, warmup_collector);
        }
        const auto warmup_end = std::chrono::steady_clock::now();
        benchmarks::publish_warmup(benchmarks::shared_results(), metadata, warmup_collector,
                                   std::chrono::duration<double, std::milli>(warmup_end - warmup_begin).count(), warmup_resources,
                                   benchmarks::read_resources());

        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            for (std::size_t index = 0; index < total_requests; ++index) {
                issue(agent, collector);
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }
        benchmarks::publish(state, measured);
    }

    rain_fn measure_download(benchmark::State &state, const path_case &config, const string &url, const client_options &options,
                             case_metadata metadata) -> void {
        const std::size_t iterations = benchmarks::environment_size("RAINY_NET_BENCH_DOWNLOAD_ITERATIONS", 3);
        const std::size_t total_bytes = config.payload_bytes;
        if (!iterations || !total_bytes) {
            benchmarks::publish_error(state, metadata, "download bytes and iterations must be positive");
            return;
        }
        metadata.notes += "; cold first request; server_timeout_ms=" +
                          benchmarks::to_text(benchmarks::environment_size("RAINY_NET_BENCH_SERVER_REQUEST_TIMEOUT_MS", 30000)) +
                          "; client_timeout_ms=" + benchmarks::to_text(options.timeout.count()) +
                          "; initial_window=" + benchmarks::to_text(options.http2.initial_window_size);
        const http_version expected = benchmarks::expected_version(config.protocol);
        client agent(url, options);
        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            for (std::size_t round = 0; round < iterations; ++round) {
                const auto request_begin = std::chrono::steady_clock::now();
                if (config.mode == path_mode::streaming_download) {
                    std::size_t received = 0;
                    bool matches = true;
                    const auto reply = agent.send(request_for("/stream"), [&](string_view block) -> std::error_code {
                        collector.observe_block(block.size());
                        matches = matches && benchmarks::matches_pattern(block, received);
                        received += block.size();
                        return {};
                    });
                    const auto request_end = std::chrono::steady_clock::now();
                    collector.add_latency(request_end - request_begin);
                    if (!reply) {
                        if (reply.error() == std::errc::timed_out) {
                            collector.add_timeout(reply.error());
                        } else {
                            collector.add_failure(reply.error());
                        }
                    } else if (reply->status() != http_code::ok) {
                        collector.add_status_mismatch();
                    } else if (reply->version() != expected) {
                        collector.add_protocol_mismatch();
                    } else if (!matches || received != total_bytes) {
                        collector.add_content_mismatch();
                    } else {
                        collector.add_success();
                        collector.add_bytes(received);
                    }
                } else {
                    const auto reply = agent.get("/big");
                    const bool matches = reply && reply->body().size() == total_bytes && benchmarks::matches_pattern(reply->body(), 0);
                    if (reply) {
                        collector.observe_block(reply->body().size());
                    }
                    const auto request_end = std::chrono::steady_clock::now();
                    collector.add_latency(request_end - request_begin);
                    if (!reply) {
                        if (reply.error() == std::errc::timed_out) {
                            collector.add_timeout(reply.error());
                        } else {
                            collector.add_failure(reply.error());
                        }
                    } else if (reply->status() != http_code::ok) {
                        collector.add_status_mismatch();
                    } else if (reply->version() != expected) {
                        collector.add_protocol_mismatch();
                    } else if (!matches) {
                        collector.add_content_mismatch();
                    } else {
                        collector.add_success();
                        collector.add_bytes(reply->body().size());
                    }
                }
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }
        benchmarks::publish(state, measured);
    }

    rain_fn measure_idle(benchmark::State &state, const path_case &config, const string &url, const string &payload,
                         const client_options &options, case_metadata metadata) -> void {
        const std::size_t connections = benchmarks::environment_size("RAINY_NET_BENCH_IDLE_CONNECTIONS", 64);
        metadata.notes = "sequential connect and revisit; clients=" + benchmarks::to_text(connections);
        const std::size_t hold_ms = benchmarks::environment_size("RAINY_NET_BENCH_IDLE_HOLD_MS", 200);
        const http_version expected = benchmarks::expected_version(config.protocol);
        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            core::collections::vector<client> agents;
            agents.reserve(connections);
            for (std::size_t index = 0; index < connections; ++index) {
                const auto request_begin = std::chrono::steady_clock::now();
                agents.emplace_back(url, options);
                const auto reply = agents.back().get("/payload");
                const auto request_end = std::chrono::steady_clock::now();
                collector.add_latency(request_end - request_begin);
                benchmarks::verify_response(reply, expected, payload, collector);
            }
            foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{static_cast<long long>(hold_ms)});
            for (auto &agent: agents) {
                const auto request_begin = std::chrono::steady_clock::now();
                const auto reply = agent.get("/payload");
                const auto request_end = std::chrono::steady_clock::now();
                collector.add_latency(request_end - request_begin);
                benchmarks::verify_response(reply, expected, payload, collector);
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }
        benchmarks::publish(state, measured);
    }

    rain_fn run_path_case(benchmark::State &state, const path_case &config) -> void {
        case_metadata metadata = describe(config);

        if (config.mode == path_mode::async_requests && !RAINY_HAS_CXX20) {
            benchmarks::publish_skipped(state, metadata, "the asynchronous client requires RAINY_HAS_CXX20");
            return;
        }
        if (config.compression && !RAINY_HAS_COMPRESSION) {
            benchmarks::publish_skipped(state, metadata, "server gzip requires RAINY_HAS_COMPRESSION");
            return;
        }

        const bool secure = config.mode == path_mode::tls_reuse || config.mode == path_mode::tls_no_reuse;
        string certificate;
        string private_key;
        if (secure) {
#if RAINY_HAS_OPENSSL
            const string fixtures = benchmarks::tls_fixture_directory();
            certificate = fixtures + "localhost-cert.pem";
            private_key = fixtures + "localhost-test-key.pem";
            if (!benchmarks::file_readable(certificate) || !benchmarks::file_readable(private_key)) {
                benchmarks::publish_skipped(state, metadata, "TLS fixtures are missing; set RAINY_NET_BENCH_TLS_DIR");
                return;
            }
#else
            benchmarks::publish_skipped(state, metadata, "TLS requires RAINY_HAS_OPENSSL");
            return;
#endif
        }

        const bool download = config.mode == path_mode::streaming_download || config.mode == path_mode::buffered_download;
        const string payload = download ? string{} : benchmarks::make_payload(config.payload_bytes, config.compressible);

        server_options server_config;
        server_config.protocol = config.protocol;
        server_config.enable_compression = config.compression;
        server_config.max_request_body_size = 16u * 1024u * 1024u;
        server_config.request_timeout = std::chrono::milliseconds{
            static_cast<long long>(benchmarks::environment_size("RAINY_NET_BENCH_SERVER_REQUEST_TIMEOUT_MS", 30000))};
        if (secure) {
#if RAINY_HAS_OPENSSL
            server_tls_options tls;
            tls.certificate_chain_file = certificate;
            tls.private_key_file = private_key;
            server_config.tls = utility::move(tls);
#endif
        }

        string big_payload;
        loopback_service service(server_config);
        service.service().get("/payload", [&payload](const request &) { return response{}.body(payload); });
        const std::size_t stream_bytes = config.payload_bytes;
        service.service().get("/stream",
                              [stream_bytes](const request &) { return response{}.source(make_stream_source(stream_bytes)); });
        if (config.mode == path_mode::buffered_download) {
            big_payload.resize(stream_bytes);
            for (std::size_t index = 0; index < stream_bytes; ++index) {
                big_payload[index] = benchmarks::pattern_byte(index);
            }
        }
        service.service().get("/big", [&big_payload](const request &) { return response{}.body(big_payload); });

        const std::error_code started = service.start();
        if (started) {
            benchmarks::publish_error(state, metadata, "server failed to start: " + started.message());
            return;
        }

        const std::size_t timeout_ms = benchmarks::environment_size("RAINY_NET_BENCH_TIMEOUT_MS", 10000);
        client_options options;
        options.protocol = config.protocol;
        options.timeout = std::chrono::milliseconds{static_cast<long long>(timeout_ms)};
        options.auto_decompress = false;
        options.http2.initial_window_size =
            static_cast<std::uint32_t>(benchmarks::environment_size("RAINY_NET_BENCH_WINDOW_BYTES", 65535));
        if (download) {
            options.max_response_body_size = 0;
            options.max_decoded_body_size = 0;
        }
        if (secure) {
#if RAINY_HAS_OPENSSL
            options.tls.ca_file = certificate;
            options.tls.server_name = "localhost";
#endif
        }

        const string url = service.url(secure ? "https" : "http");
        switch (config.mode) {
            case path_mode::sync_requests:
                measure_sync(state, config, url, payload, options, metadata);
                break;
#if RAINY_HAS_CXX20
            case path_mode::async_requests:
                measure_async(state, config, url, payload, options, metadata);
                break;
#endif
            case path_mode::tls_reuse:
            case path_mode::tls_no_reuse:
                measure_tls(state, config, url, payload, options, metadata, service.port());
                break;
            case path_mode::gzip_compare:
                measure_gzip(state, config, url, payload, options, metadata);
                break;
            case path_mode::streaming_download:
            case path_mode::buffered_download:
                measure_download(state, config, url, options, metadata);
                break;
            case path_mode::idle_connections:
            default:
                measure_idle(state, config, url, payload, options, metadata);
                break;
        }
    }

    rain_fn register_path_benchmarks() -> void {
        const protocol_policy policies[] = {protocol_policy::http_1_1_only, protocol_policy::http_2_only};
        const std::size_t download_bytes = benchmarks::environment_size("RAINY_NET_BENCH_DOWNLOAD_BYTES", 64u * 1024u * 1024u);
        const string download_label = benchmarks::to_text(download_bytes) + "B";

        for (const protocol_policy policy: policies) {
            path_case config;
            config.mode = path_mode::sync_requests;
            config.protocol = policy;
            config.name = "http/paths/sync/" + benchmarks::protocol_name(policy) + "/1024B";
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);

            config.mode = path_mode::async_requests;
            config.name = "http/paths/async/" + benchmarks::protocol_name(policy) + "/1024B";
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);

            config.mode = path_mode::tls_reuse;
            config.name = "http/tls/reuse/" + benchmarks::protocol_name(policy);
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);

            config.mode = path_mode::tls_no_reuse;
            config.name = "http/tls/no-reuse/" + benchmarks::protocol_name(policy);
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);

            config.mode = path_mode::streaming_download;
            config.payload_bytes = download_bytes;
            config.name = "http/download/streaming/" + benchmarks::protocol_name(policy) + "/" + download_label;
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);

            config.mode = path_mode::buffered_download;
            config.payload_bytes = download_bytes;
            config.name = "http/download/buffered/" + benchmarks::protocol_name(policy) + "/" + download_label;
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);

            config.mode = path_mode::idle_connections;
            config.payload_bytes = 1024;
            config.name = "http/idle/" + benchmarks::protocol_name(policy);
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);
        }

        for (const bool compressible: {true, false}) {
            for (const bool compression: {false, true}) {
                path_case config;
                config.mode = path_mode::gzip_compare;
                config.protocol = protocol_policy::http_1_1_only;
                config.compressible = compressible;
                config.compression = compression;
                config.payload_bytes = 64u * 1024u;
                config.name = "http/gzip/";
                config.name += compressible ? "compressible" : "incompressible";
                config.name += "/";
                config.name += compression ? "on" : "off";
                benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_path_case(state, config); })
                    ->Iterations(1)
                    ->UseManualTime()
                    ->Unit(benchmark::kMillisecond);
            }
        }
    }

    struct path_registrar {
        path_registrar() {
            register_path_benchmarks();
        }
    };

    path_registrar http_paths_registration;
}
