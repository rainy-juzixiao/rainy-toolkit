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
#include <catch2/catch_test_macros.hpp>
#include <rainy/core/concurrency/atomic.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/server.hpp>
#include <rainy/networking/http/sse.hpp>

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
    using events = rainy::core::collections::vector<sse::event>;
    using milliseconds = std::chrono::milliseconds;

    void check_event(const sse::event &actual, const sse::event &expected) {
        CHECK(actual.type == expected.type);
        CHECK(actual.data == expected.data);
        CHECK(actual.id == expected.id);
        CHECK(actual.retry == expected.retry);
    }

    class service {
    public:
        explicit service(const server_options &options) : listener(options) {
        }

        ~service() {
            listener.stop();
            if (worker.joinable()) {
                worker.join();
            }
        }

        string start() {
            REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}));
            const auto port = listener.local_address().port;
            REQUIRE(port != 0);
            char digits[5];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), port);
            string url = "http://127.0.0.1:";
            url.append(digits, static_cast<std::size_t>(converted.ptr - digits));
            worker.start([this] { listener.serve(); });
            return url;
        }

        server listener;

    private:
        rainy::foundation::concurrency::thread worker;
    };
}

TEST_CASE("SSE decodes fields and retains only id and retry across events", "[sse]") {
    constexpr char wire[] = ":\n: note\nunknown: ignored\nevent: discarded\nid: before\nretry: 120\n\n"
                            "data: hello\n\nevent: custom\nid: next\ndata:a\ndata: b\ndata:  c\n\n"
                            "event: overwritten\nevent:\nid: ignored\0suffix\nretry: 1000x\nretry: -0\nretry: +1\n"
                            "retry: 999999999999999999999999999999\nretry:\ndata\n\n"
                            "id\nretry: 0\ndata:\n\n";
    sse::decoder decoder;
    events out;
    auto error = std::make_error_code(std::errc::io_error);
    decoder.feed({wire, sizeof(wire) - 1}, out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 4);
    check_event(out[0], {"message", "hello", "before", milliseconds{120}});
    check_event(out[1], {"custom", "a\nb\n c", "next", milliseconds{120}});
    check_event(out[2], {"message", "", "next", milliseconds{120}});
    check_event(out[3], {"message", "", "", milliseconds{0}});
    CHECK(decoder.last_event_id().empty());

    decoder.feed("id: latest\n\n", out, error);
    REQUIRE_FALSE(error);
    CHECK(out.size() == 4);
    CHECK(decoder.last_event_id() == "latest");
}

TEST_CASE("SSE parses split BOM, UTF-8 and mixed line endings incrementally", "[sse]") {
    constexpr string_view bom = "\xef\xbb\xbf";
    constexpr string_view wire = "\xef\xbb\xbf"
                                 "data: \xe4\xbd\xa0\r\ndata: %20\\n\r"
                                 "data: \xef\xbb\xbf\xff\n\r\n"
                                 "\xef\xbb\xbf"
                                 "data: ignored\ndata: last\r\r";
    sse::decoder bulk;
    sse::decoder incremental;
    events expected;
    events actual;
    std::error_code error;
    bulk.feed(wire, expected, error);
    REQUIRE_FALSE(error);
    for (const char &byte: wire) {
        incremental.feed({&byte, 1}, actual, error);
        REQUIRE_FALSE(error);
    }
    REQUIRE(expected.size() == 2);
    REQUIRE(actual.size() == expected.size());
    check_event(expected[0], {"message", "\xe4\xbd\xa0\n%20\\n\n\xef\xbb\xbf\xff", ""});
    check_event(expected[1], {"message", "last", ""});
    check_event(actual[0], expected[0]);
    check_event(actual[1], expected[1]);

    incremental.reset();
    actual.clear();
    incremental.feed(bom, actual, error);
    incremental.feed(bom, actual, error);
    incremental.feed("data: ignored\n\n\xef\xbb"
                     "data: ignored\ndata: kept\n\n",
                     actual, error);
    REQUIRE_FALSE(error);
    REQUIRE(actual.size() == 1);
    CHECK(actual[0].data == "kept");

    incremental.reset();
    actual.clear();
    incremental.feed("\xef", actual, error);
    incremental.feed("\xbb"
                     "data: ignored\ndata: kept\r\r",
                     actual, error);
    REQUIRE_FALSE(error);
    REQUIRE(actual.size() == 1);
    CHECK(actual[0].data == "kept");
}

TEST_CASE("SSE enforces a cumulative limit and retains completed output on error", "[sse]") {
    sse::decoder decoder{6};
    events out;
    std::error_code error;
    decoder.feed("data:x\r\n\n"
                 "data\nxx",
                 out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 1);
    decoder.feed("x\n\nid: y\n", out, error);
    CHECK(error == std::errc::message_size);
    CHECK(decoder.last_event_id().empty());
    decoder.finish();
    decoder.feed({}, out, error);
    CHECK(error == std::errc::message_size);
    CHECK(out.size() == 1);
    decoder.reset();
    decoder.feed("\xef\xbb\xbf"
                 "data:y\n\n",
                 out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 2);
    CHECK(out.back().data == "y");
    decoder.feed("data:xx\n\n", out, error);
    CHECK(error == std::errc::message_size);
}

TEST_CASE("SSE finish discards incomplete lines and undispatched events", "[sse]") {
    sse::decoder decoder;
    events out;
    std::error_code error;
    decoder.feed("id: kept\nretry: 80\nevent: dropped\ndata: lost\nid: partial", out, error);
    REQUIRE_FALSE(error);
    decoder.finish();
    CHECK(out.empty());
    CHECK(decoder.last_event_id() == "kept");
    decoder.feed("\ndata: new\n\n", out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 1);
    check_event(out.back(), {"message", "new", "kept", milliseconds{80}});
    decoder.reset();
    CHECK(decoder.last_event_id().empty());
    decoder.feed("data: reset\n\n", out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 2);
    check_event(out.back(), {"message", "reset", ""});
}

TEST_CASE("SSE encodes canonical field order and round-trips multiline payloads", "[sse]") {
    const sse::event input{"status", "\n alpha\n\nbeta\n", " 42", milliseconds{500}};
    auto error = std::make_error_code(std::errc::io_error);
    const auto wire = sse::encode(input, error);
    REQUIRE_FALSE(error);
    CHECK(wire == "event: status\nid:  42\nretry: 500\ndata: \ndata:  alpha\ndata: \ndata: beta\ndata: \n\n");
    sse::decoder decoder;
    events out;
    decoder.feed(wire, out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 1);
    check_event(out[0], input);

    const sse::event maximum{"message", "x", "", (milliseconds::max)()};
    const auto max_wire = sse::encode(maximum, error);
    REQUIRE_FALSE(error);
    decoder.feed(max_wire, out, error);
    REQUIRE_FALSE(error);
    REQUIRE(out.size() == 2);
    CHECK(out.back().retry == (milliseconds::max)());

    const auto empty = sse::encode({"named", "", "new-id"}, error);
    REQUIRE_FALSE(error);
    CHECK(empty == "event: named\nid: new-id\n\n");
    decoder.feed(empty, out, error);
    REQUIRE_FALSE(error);
    CHECK(out.size() == 2);
    CHECK(decoder.last_event_id() == "new-id");
    CHECK(sse::encode({}, error) == "\n");
    CHECK(sse::encode({"", "a\rb", ""}, error) == "data: a\rb\n\n");
    CHECK((sse::encode({"", string{"a\0b", 3}, ""}, error) == string{"data: a\0b\n\n", 11}));
}

TEST_CASE("SSE rejects injected field separators and negative retry values", "[sse]") {
    std::error_code error;
    constexpr char forbidden[] = {'\r', '\n', '\0'};
    for (const char byte: forbidden) {
        const string invalid{&byte, 1};
        CHECK(sse::encode({invalid, "payload", ""}, error).empty());
        CHECK(error == std::errc::invalid_argument);
        CHECK(sse::encode({"", "payload", invalid}, error).empty());
        CHECK(error == std::errc::invalid_argument);
    }
    CHECK(sse::encode({"", "", "", milliseconds{-1}}, error).empty());
    CHECK(error == std::errc::invalid_argument);
}

TEST_CASE("SSE runs over HTTP/1.1 chunked and HTTP/2 streaming bodies", "[sse]") {
    auto policy = protocol_policy::http_1_1_only;
    auto version = http_version::http_1_1;
    SECTION("HTTP/1.1") {
    }
    SECTION("HTTP/2") {
        policy = protocol_policy::http_2_only;
        version = http_version::http_2;
    }

    const sse::event first{"status", "one", "1", milliseconds{200}};
    const sse::event second{"message", "two\ncontinued", "2", milliseconds{200}};
    const sse::event third{"done", "three", "3", milliseconds{200}};
    string wire;
    for (const auto *item: {&first, &second, &third}) {
        std::error_code error;
        wire.append(sse::encode(*item, error));
        REQUIRE_FALSE(error);
    }

    rainy::core::concurrency::atomic<unsigned> calls{0};
    server_options config;
    config.protocol = policy;
    service endpoint(config);
    const auto interrupted = std::make_error_code(std::errc::permission_denied);
    endpoint.listener.get("/events", [&](const request &) {
        return response{}
            .header("Content-Type", sse::content_type)
            .source([&, offset = std::size_t{0}](string &output, std::size_t) mutable -> std::error_code {
                calls.fetch_add(1);
                if (offset < wire.size()) {
                    output.push_back(wire[offset++]);
                }
                return {};
            });
    });
    endpoint.listener.get("/broken", [interrupted](const request &) {
        return response{}
            .header("Content-Type", sse::content_type)
            .source([interrupted, sent = false](string &output, std::size_t) mutable -> std::error_code {
                if (sent) {
                    return interrupted;
                }
                sent = true;
                output = "data: incomplete";
                return {};
            });
    });

    const auto url = endpoint.start();
    client_options options;
    options.protocol = policy;
    client agent(url, options);
    request_target target;
    target.path("/events");
    request incoming{"GET", target};
    incoming.headers({{"Accept", string{sse::content_type}}});

    const auto head = agent.head("/events");
    REQUIRE(head);
    CHECK(head->status() == http_code::ok);
    CHECK(head->body().empty());
    CHECK(calls.load() == 0);

    CHECK(agent.send(incoming, [&](string_view) { return interrupted; }).error() == interrupted);
    request_target broken;
    broken.path("/broken");
    sse::decoder failed_decoder;
    events failed_events;
    const auto failed = agent.send(request{"GET", broken}, [&](string_view bytes) {
        std::error_code error;
        failed_decoder.feed(bytes, failed_events, error);
        return error;
    });
    CHECK_FALSE(failed);
    failed_decoder.finish();
    CHECK(failed_events.empty());

    sse::decoder decoder;
    events out;
    std::size_t sink_calls = 0;
    const auto reply = agent.send(incoming, [&](string_view bytes) {
        ++sink_calls;
        std::error_code error;
        decoder.feed(bytes, out, error);
        return error;
    });
    REQUIRE(reply);
    CHECK(reply->version() == version);
    CHECK(reply->body().empty());
    bool event_stream = false;
    string_view decoded_chunked_length;
    for (const auto &field: reply->headers()) {
        const auto name = field.name.to_lower_copy();
        event_stream = event_stream || (name == "content-type" && string_view{field.value} == sse::content_type);
        CHECK(name != "transfer-encoding");
        if (name == "content-length") {
            decoded_chunked_length = field.value;
        }
    }
    CHECK(event_stream);
    if (version == http_version::http_1_1) {
        CHECK(sink_calls > 1);
        REQUIRE_FALSE(decoded_chunked_length.empty());
        std::size_t length = 0;
        const auto parsed = rainy::core::text::from_chars(decoded_chunked_length.data(),
                                                          decoded_chunked_length.data() + decoded_chunked_length.size(), length);
        REQUIRE(parsed.ec == std::errc{});
        CHECK(length == wire.size());
    }
    decoder.finish();
    REQUIRE(out.size() == 3);
    check_event(out[0], first);
    check_event(out[1], second);
    check_event(out[2], third);
}
