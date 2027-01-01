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
#include <catch2/catch_test_macros.hpp>
#include <rainy/networking/http/benchmarks/http_benchmark_support.hpp>

namespace {
    using namespace rainy::networking::http::benchmarks;

    rain_fn lines_in(const string &path) -> std::size_t {
        std::ifstream file(path.c_str());
        REQUIRE(file.good());
        std::size_t count = 0;
        char ch{};
        while (file.get(ch)) {
            if (ch == '\n') {
                ++count;
            }
        }
        return count;
    }
}

TEST_CASE("Benchmark failures never contribute successes or latency samples", "[benchmark]") {
    sample_collector errors;
    errors.add_latency(std::chrono::milliseconds{30});
    errors.add_failure(std::make_error_code(std::errc::connection_reset));
    errors.add_latency(std::chrono::milliseconds{40});
    errors.add_timeout(std::make_error_code(std::errc::timed_out));
    const auto result = errors.finalize({}, 1000, {}, {});
    CHECK(result.requests == 2);
    CHECK(result.success == 0);
    CHECK(result.failed == 1);
    CHECK(result.timed_out == 1);
    CHECK(result.success_samples == 0);
    CHECK(result.failure_samples == 2);
    CHECK(result.failure_p50_us == 35000);
    CHECK(result.throughput_rps == 0);
    CHECK(result.attempts_per_s == 2);
    CHECK(result.throughput_mib_per_s == 0);

    sample_collector mixed;
    mixed.add_latency(std::chrono::microseconds{11});
    mixed.add_success();
    mixed.add_bytes(1024u * 1024u);
    mixed.merge(errors);
    mixed.add_latency(std::chrono::seconds{5});
    mixed.add_content_mismatch();
    const auto total = mixed.finalize({}, 2000, {}, {});
    CHECK(total.samples == 4);
    CHECK(total.p99_us == 11);
    CHECK(total.failure_samples == 3);
    CHECK(total.failure_p50_us == 40000);
    CHECK(total.attempts_per_s == 2);
    CHECK(total.throughput_rps == 0.5);
    CHECK(total.throughput_mib_per_s == 0.5);
}

TEST_CASE("Benchmark downloads reject a changed byte without a length change", "[benchmark]") {
    string body(65539, ' ');
    for (std::size_t index = 0; index < body.size(); ++index) {
        body[index] = pattern_byte(index);
    }
    CHECK(matches_pattern(body, 0));
    CHECK(matches_pattern(string_view{body}.substr(17), 17));
    body[65536] ^= 1;
    CHECK_FALSE(matches_pattern(body, 0));
    CHECK_FALSE(matches_pattern(string_view{body}.substr(17), 17));
}

TEST_CASE("Benchmark repeated output replaces both artifacts and keeps missing percentiles explicit", "[benchmark]") {
    const string stem =
        "statistics-test-" + to_text(static_cast<std::size_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto prefix = result_sink::output_directory() + "/" + stem;
    const auto csv = prefix + ".csv";
    const auto json = prefix + ".json";
    sample_collector collector;
    collector.add_latency(std::chrono::milliseconds{99});
    collector.add_failure();
    const auto result = collector.finalize({}, 99, {}, {});
    {
        result_sink writer(stem);
        writer.append(result);
        writer.append(result);
        CHECK(lines_in(csv) == 3);
    }
    {
        result_sink writer(stem);
        writer.append(result);
    }
    CHECK(lines_in(csv) == 2);
    std::ifstream stream(json.c_str());
    string content;
    char ch{};
    while (stream.get(ch)) {
        content.push_back(ch);
    }
    stream.close();
    REQUIRE(content.find("\"p99_us\": null") != string::npos);
    CHECK(content.find("\"failure_p99_us\": 99000") != string::npos);
    CHECK(content.find("},\n    {") == string::npos);
    CHECK(std::filesystem::remove(csv.c_str()));
    CHECK(std::filesystem::remove(json.c_str()));
}
