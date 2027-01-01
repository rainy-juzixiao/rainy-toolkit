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
#include <rainy/networking/http/implements/http2/hpack_decoder.hpp>
#include <rainy/networking/http/implements/http2/hpack_encoder.hpp>
#include <rainy/networking/http/implements/http2/hpack_huffman.hpp>

namespace rainy::networking::http::benchmarks::implements {
    using benchmarks::case_metadata;
    using benchmarks::case_result;
    using benchmarks::sample_collector;
    using benchmarks::string;

    /**
     * @brief Selects one HPACK micro benchmark operation.
     */
    enum class hpack_mode {
        encode_fields,
        decode_fields,
        huffman_encode,
        huffman_decode
    };

    /**
     * @brief Describes one HPACK micro benchmark workload.
     */
    struct hpack_case {
        hpack_mode mode{hpack_mode::encode_fields};
        string name;
    };

    rain_fn request_fields() -> header_fields {
        header_fields fields;
        fields.push_back(header_field{":method", "GET"});
        fields.push_back(header_field{":scheme", "https"});
        fields.push_back(header_field{":path", "/payload"});
        fields.push_back(header_field{":authority", "127.0.0.1:8080"});
        fields.push_back(header_field{"user-agent", "rainy-toolkit-networking-benchmark/1.0"});
        fields.push_back(header_field{"accept", "*/*"});
        fields.push_back(header_field{"accept-encoding", "gzip"});
        fields.push_back(header_field{"cache-control", "no-cache"});
        return fields;
    }

    rain_fn run_hpack_case(benchmark::State &state, const hpack_case &config) -> void {
        const std::size_t operations = benchmarks::environment_size("RAINY_NET_BENCH_MICRO_OPERATIONS", 200000);
        const std::size_t sample_stride = benchmarks::environment_size("RAINY_NET_BENCH_MICRO_SAMPLE_STRIDE", 16);

        case_metadata metadata;
        metadata.name = config.name;
        metadata.protocol = "h2";
        metadata.connection_model = "in-process";
        metadata.payload_kind = "header-block";
        metadata.payload_bytes = 0;
        metadata.concurrency = 1;
        metadata.threads = 1;
        metadata.notes = "micro benchmark; latency samples cover every sampled operation only";

        if (!sample_stride || !operations) {
            benchmarks::publish_error(state, metadata, "sample stride and operation count must be positive");
            return;
        }
        const header_fields fields = request_fields();
        http2::hpack_encoder encoder;
        const string encoded = encoder.encode(fields);
        http2::hpack_decoder decoder;
        const string text = "rainy-toolkit-networking-benchmark/1.0";
        const string huffman = http2::hpack_huffman_encode(text);

        case_result measured;
        for (auto _: state) {
            const auto resources_before = benchmarks::read_resources();
            const auto begin = std::chrono::steady_clock::now();
            sample_collector collector;
            http2::hpack_encoder loop_encoder;
            http2::hpack_decoder loop_decoder;
            for (std::size_t index = 0; index < operations; ++index) {
                const bool sampled = index % sample_stride == 0;
                const auto operation_begin = sampled ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
                bool ok = true;
                switch (config.mode) {
                    case hpack_mode::encode_fields: {
                        const string block = loop_encoder.encode(fields);
                        ok = !block.empty();
                        break;
                    }
                    case hpack_mode::decode_fields: {
                        header_fields decoded;
                        ok = loop_decoder.decode(encoded, decoded, 4096) == http2::hpack_result::success && !decoded.empty();
                        break;
                    }
                    case hpack_mode::huffman_encode: {
                        const string block = http2::hpack_huffman_encode(text);
                        ok = !block.empty();
                        break;
                    }
                    case hpack_mode::huffman_decode:
                    default: {
                        string decoded;
                        ok = http2::hpack_huffman_decode(huffman, decoded, 256) && decoded == text;
                        break;
                    }
                }
                if (sampled) {
                    collector.add_latency(std::chrono::steady_clock::now() - operation_begin);
                }
                if (ok) {
                    collector.add_success();
                } else {
                    collector.add_failure();
                }
            }
            const auto end = std::chrono::steady_clock::now();
            const auto resources_after = benchmarks::read_resources();
            const double elapsed_ms = std::chrono::duration<double, std::milli>(end - begin).count();
            measured = collector.finalize(metadata, elapsed_ms, resources_before, resources_after);
            state.SetIterationTime(elapsed_ms / 1000.0);
        }

        state.counters["operations"] = static_cast<double>(measured.requests);
        benchmarks::publish(state, measured);
    }

    rain_fn register_hpack_benchmarks() -> void {
        const hpack_mode modes[] = {hpack_mode::encode_fields, hpack_mode::decode_fields, hpack_mode::huffman_encode,
                                    hpack_mode::huffman_decode};
        for (const hpack_mode mode: modes) {
            hpack_case config;
            config.mode = mode;
            config.name = "http/hpack/";
            switch (mode) {
                case hpack_mode::encode_fields:
                    config.name += "encode";
                    break;
                case hpack_mode::decode_fields:
                    config.name += "decode";
                    break;
                case hpack_mode::huffman_encode:
                    config.name += "huffman-encode";
                    break;
                case hpack_mode::huffman_decode:
                default:
                    config.name += "huffman-decode";
                    break;
            }
            benchmark::RegisterBenchmark(config.name.c_str(), [config](benchmark::State &state) { run_hpack_case(state, config); })
                ->Iterations(1)
                ->UseManualTime()
                ->Unit(benchmark::kMillisecond);
        }
    }

    struct hpack_registrar {
        hpack_registrar() {
            register_hpack_benchmarks();
        }
    };

    hpack_registrar http_hpack_registration;
}
