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
#include <rainy/networking/websocket/benchmarks/websocket_benchmark_support.hpp>

namespace rainy::networking::websocket::benchmarks::implements {
    using benchmarks::case_metadata;
    using benchmarks::case_result;
    using benchmarks::loopback_socket_service;
    using benchmarks::sample_collector;
    using benchmarks::string;

    /**
     * @brief Describes one WebSocket round trip workload.
     */
    struct socket_case {
        message_type type{message_type::text};
        std::size_t payload_bytes{1024};
        bool compressible{true};
        bool deflate{false};
        transport_policy transport{transport_policy::http_1_1};
        string name;
    };

    rain_fn echo_handler(std::error_code error, server::connection &connection) -> void {
        message input;
        while (!error && connection.receive(input)) {
            if (const auto sent = connection.send(input.type, input.data); !sent) {
                break;
            }
        }
    }

    rain_fn exchange(client &agent, const socket_case &config, const string &payload, sample_collector &collector) -> void {
        const auto begin = std::chrono::steady_clock::now();
        const auto sent = agent.send(config.type, payload);
        message echoed;
        const auto received = sent ? agent.receive(echoed) : sent;
        const auto end = std::chrono::steady_clock::now();
        collector.add_latency(end - begin);
        benchmarks::verify_echo(sent, received, echoed, config.type, payload, collector);
    }

    rain_fn run_socket_case(benchmark::State &state, const socket_case &config) -> void {
        const std::size_t total_messages = http::benchmarks::environment_size("RAINY_NET_BENCH_TOTAL_REQUESTS", 1000);
        const std::size_t warmup_messages = http::benchmarks::environment_size("RAINY_NET_BENCH_WARMUP", 32);
        const std::size_t timeout_ms = http::benchmarks::environment_size("RAINY_NET_BENCH_TIMEOUT_MS", 10000);

        case_metadata metadata;
        metadata.name = config.name;
        metadata.protocol = config.transport == transport_policy::http_2 ? "h2" : "h1";
        metadata.connection_model = "single-connection";
        metadata.payload_kind = config.compressible ? "compressible" : "incompressible";
        metadata.payload_bytes = config.payload_bytes;
        metadata.concurrency = 1;
        metadata.threads = 1;
        metadata.notes = config.deflate ? "permessage-deflate requested" : "permessage-deflate disabled";

        if (config.deflate && !RAINY_HAS_COMPRESSION) {
            benchmarks::publish_skipped(state, metadata, "permessage-deflate requires RAINY_HAS_COMPRESSION");
            return;
        }

        const bool secure = config.transport == transport_policy::http_2;
#if RAINY_HAS_OPENSSL
        const string fixtures = http::benchmarks::tls_fixture_directory();
        const string certificate = fixtures + "localhost-cert.pem";
        const string private_key = fixtures + "localhost-test-key.pem";
#else
        const string certificate;
        const string private_key;
#endif
        if (secure) {
#if RAINY_HAS_OPENSSL
            if (!http::benchmarks::file_readable(certificate) || !http::benchmarks::file_readable(private_key)) {
                benchmarks::publish_skipped(state, metadata, "TLS fixtures are missing; set RAINY_NET_BENCH_TLS_DIR");
                return;
            }
#else
            benchmarks::publish_skipped(state, metadata, "secure transport requires RAINY_HAS_OPENSSL");
            return;
#endif
        }

        const bool text_message = config.type == message_type::text;
        const bool high_entropy_text = text_message && !config.compressible;
        const string payload = high_entropy_text ? http::benchmarks::make_text_payload(config.payload_bytes)
                                                 : http::benchmarks::make_payload(config.payload_bytes, config.compressible);
        if (high_entropy_text) {
            metadata.payload_kind = "high-entropy-utf8";
            metadata.notes += "; random bytes are not valid UTF-8, text uses printable ASCII";
        }

        server_options server_config;
        server_config.host = "127.0.0.1";
        server_config.transport = config.transport;
        server_config.idle_timeout = std::chrono::milliseconds{static_cast<long long>(timeout_ms)};
        server_config.shutdown_timeout = std::chrono::seconds{2};
        server_config.enable_permessage_deflate = config.deflate;
        if (secure) {
#if RAINY_HAS_OPENSSL
            server_tls_options tls;
            tls.certificate_chain_file = certificate;
            tls.private_key_file = private_key;
            server_config.tls = utility::move(tls);
#endif
        }

        loopback_socket_service service(server_config);
        const std::error_code started = service.start(server::handler_type{echo_handler});
        if (started) {
            benchmarks::publish_error(state, metadata, "listener failed to start: " + started.message());
            return;
        }

        client_options options;
        options.transport = config.transport;
        options.idle_timeout = std::chrono::milliseconds{static_cast<long long>(timeout_ms)};
        options.handshake_timeout = std::chrono::milliseconds{static_cast<long long>(timeout_ms)};
        options.enable_permessage_deflate = config.deflate;
        if (secure) {
#if RAINY_HAS_OPENSSL
            options.tls.ca_file = certificate;
            options.tls.server_name = "localhost";
#endif
        }

        client agent(options);
        const string url = service.url(secure ? "wss" : "ws");
        const auto connected = agent.connect(url);
        if (!connected) {
            benchmarks::publish_error(state, metadata, "handshake failed: " + connected.error().message());
            return;
        }

        const auto negotiated = agent.negotiated_transport();
        const bool compressed = agent.negotiated_permessage_deflate();
        metadata.notes += compressed ? "; permessage-deflate negotiated" : "; permessage-deflate not negotiated";
        metadata.notes += "; negotiated transport " + string{negotiated == transport_policy::http_2 ? "h2" : "h1"};
        if (negotiated != config.transport || compressed != config.deflate) {
            benchmarks::publish_error(state, metadata, "unexpected WebSocket negotiation: " + metadata.notes);
            return;
        }

        const auto warmup_begin = std::chrono::steady_clock::now();
        const auto warmup_resources = http::benchmarks::read_resources();
        sample_collector warmup_collector;
        for (std::size_t index = 0; index < warmup_messages; ++index) {
            exchange(agent, config, payload, warmup_collector);
        }
        const auto warmup_end = std::chrono::steady_clock::now();
        case_metadata warmup_metadata = metadata;
        warmup_metadata.name = config.name + "/warmup";
        case_result warmup_result =
            warmup_collector.finalize(warmup_metadata, std::chrono::duration<double, std::milli>(warmup_end - warmup_begin).count(),
                                      warmup_resources, http::benchmarks::read_resources());
        warmup_result.status = "warmup";
        benchmarks::shared_results().append(warmup_result);

        case_result measured;
        for (auto _: state) {
            const auto resources_before = http::benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            for (std::size_t index = 0; index < total_messages; ++index) {
                exchange(agent, config, payload, collector);
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = http::benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }

        agent.close();
        benchmarks::publish(state, measured);
    }

    rain_fn register_socket_benchmarks() -> void {
        const message_type types[] = {message_type::text, message_type::binary};
        const std::size_t sizes[] = {64, 1024, 64u * 1024u};
        for (const message_type type: types) {
            for (const std::size_t size: sizes) {
                socket_case config;
                config.type = type;
                config.payload_bytes = size;
                config.name = "websocket/rtt/";
                config.name += type == message_type::text ? "text" : "binary";
                config.name += "/h1/";
                config.name += http::benchmarks::to_text(size);
                config.name += "B";
                benchmark::RegisterBenchmark(config.name.c_str(),
                                             [config](benchmark::State &state) { run_socket_case(state, config); })
                    ->Iterations(1)
                    ->UseManualTime()
                    ->Unit(benchmark::kMillisecond);
            }
        }

        for (const message_type type: types) {
            for (const bool compressible: {true, false}) {
                for (const bool deflate: {false, true}) {
                    socket_case config;
                    config.type = type;
                    config.payload_bytes = 1024;
                    config.compressible = compressible;
                    config.deflate = deflate;
                    config.name = "websocket/compression/";
                    config.name += type == message_type::text ? "text" : "binary";
                    config.name += "/";
                    if (type == message_type::text && !compressible) {
                        config.name += "high-entropy-utf8";
                    } else {
                        config.name += compressible ? "compressible" : "incompressible";
                    }
                    config.name += "/";
                    config.name += deflate ? "deflate-on" : "deflate-off";
                    benchmark::RegisterBenchmark(config.name.c_str(),
                                                 [config](benchmark::State &state) { run_socket_case(state, config); })
                        ->Iterations(1)
                        ->UseManualTime()
                        ->Unit(benchmark::kMillisecond);
                }
            }
        }

        for (const message_type type: types) {
            socket_case config;
            config.type = type;
            config.payload_bytes = 1024;
            config.transport = transport_policy::http_2;
            config.name = "websocket/rtt/";
            config.name += type == message_type::text ? "text" : "binary";
            config.name += "/h2-tls/";
            config.name += http::benchmarks::to_text(config.payload_bytes);
            config.name += "B";
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_socket_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);
        }
    }

    struct socket_registrar {
        socket_registrar() {
            register_socket_benchmarks();
        }
    };

    socket_registrar websocket_rtt_registration;
}
