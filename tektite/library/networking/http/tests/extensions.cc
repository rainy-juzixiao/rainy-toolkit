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
#include <rainy/core/algorithm/minmax.hpp>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/platform.hpp>
#include <rainy/core/text/charconv.hpp>
#include <rainy/foundation/concurrency/thread.hpp>
#include <rainy/foundation/io/network/implements/wait_hook.hpp>
#include <rainy/networking/http/client.hpp>
#include <rainy/networking/http/implements/http2/connection.hpp>
#include <rainy/networking/http/server.hpp>
#if RAINY_USING_WINDOWS
#include <windows.h>
#endif

namespace {
    using namespace rainy::networking::http;
    using rainy::core::text::string;
    using rainy::core::text::string_view;
#if RAINY_HAS_CXX20
    using rainy::foundation::coroutine::task;
#endif

    TEST_CASE("HTTP query values and form encoding remain distinct", "[network-ext]") {
        std::error_code ec;
        CHECK(url_encode("a +/") == "a%20%2B%2F");
        CHECK(url_decode("%252F+a", ec) == "%2F+a");
        CHECK_FALSE(ec);
        CHECK(parse_query("x=1&broken=%0z", ec).empty());
        CHECK(ec == std::errc::invalid_argument);
        request_target target;
        target.query("x=a+b&x=%26%3D&blank=&flag");
        request req("GET", rainy::utility::move(target));
        auto values = req.query_params("x");
        REQUIRE(values.size() == 2);
        CHECK(values[0] == "a+b");
        CHECK(values[1] == "&=");
        CHECK(req.has_query_param("flag"));
        REQUIRE(req.query_param("blank"));
        CHECK(req.query_param("blank")->empty());
        CHECK_FALSE(req.query_param("missing"));
        req.form({{"x", "a b+"}, {"x", "two"}});
        CHECK(req.body() == "x=a+b%2B&x=two");
        REQUIRE(req.form_params("x").size() == 2);
        CHECK(*req.form_param("x") == "a b+");
    }

    TEST_CASE("HTTP cookies and multipart keep separate values and binary bytes", "[network-ext]") {
        request req;
        req.cookie("first", "a=b").cookie("second", "two");
        REQUIRE(req.cookie("first"));
        CHECK(*req.cookie("first") == "a=b");
        CHECK(*req.cookie("second") == "two");
        response res;
        res.set_cookie("a", "1", "HttpOnly; Secure").set_cookie("b", "2");
        CHECK(res.headers().size() == 2);
        CHECK_THROWS(res.set_cookie("a", "1\r\nExtra: injected"));
        CHECK_THROWS(req.cookie("a", "x; b=y"));
        form_part upload;
        upload.name = "file";
        upload.filename.emplace("a;\"b.txt");
        upload.data = string("a\0b", 3);
        upload.content_type = "application/octet-stream";
        req.multipart({{"label", {}, {}, "demo"}, upload}, "Test-42");
        REQUIRE(req.form_param("label"));
        CHECK(*req.form_param("label") == "demo");
        auto file = req.file("file");
        REQUIRE(file);
        CHECK(file->data == upload.data);
        CHECK(*file->filename == *upload.filename);
        std::error_code ec;
        CHECK(parse_multipart(req.body(), req.header("Content-Type"), ec, 1).empty());
        CHECK(ec == std::errc::message_size);
        CHECK(parse_multipart("bad", req.header("Content-Type"), ec).empty());
        CHECK(ec);
        CHECK_THROWS(req.multipart({upload}, "\r\n"));
    }

    struct live_server {
        explicit live_server(server_options options = {}) : service(rainy::utility::move(options)) {
        }
        server service;
#if RAINY_HAS_CXX20
        rainy::foundation::coroutine::promise<std::error_code> done;
#else
        rainy::foundation::concurrency::thread worker;
#endif
        bool started = false;

        rain_fn start() -> string {
            REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
            char port[6];
            auto end = rainy::core::text::to_chars(port, port + 6, service.local_address().port);
#if RAINY_HAS_CXX20
            done = service.async_serve();
#else
            worker.start([this] { service.serve(); });
#endif
            started = true;
            return "http://127.0.0.1:" + string(port, static_cast<std::size_t>(end.ptr - port));
        }

        ~live_server() {
            if (started) {
                service.stop();
#if RAINY_HAS_CXX20
                done.wait();
#else
                worker.join();
#endif
            }
        }
    };

#if RAINY_HAS_CXX20
    TEST_CASE("HTTP grouped routes, middleware and coroutine requests", "[network-ext]") {
        live_server backend;
        backend.service.get("/value", [](const request &) { return response::ok("answer"); });
        client upstream(backend.start());
        live_server app;
        app.service.use([](const request &, const server::next_handler &next) {
            auto reply = next();
            reply.header("X-Global", "yes");
            return reply;
        });
        app.service.group("/api/", [&](server &routes) {
            routes.use([](const request &req, const server::next_handler &next) {
                if (req.header("X-Block") == "1") {
                    return response{http_code::forbidden};
                }
                return next();
            });
            routes.get("/files/*", [](const request &req) { return response::ok(req.path_param("*")); });
            routes.get("/files/{id}", [&](const request &req) -> task<response> {
                auto res = co_await upstream.async_get("/value");
                if (!res) {
                    co_return response::error();
                }
                co_return response::ok(res->body() + ":" + string(req.path_param("id")));
            });
            routes.get("/files/static", [](const request &) { return response::ok("fixed"); });
            routes.post("/upload", [](const request &req) {
                auto part = req.file("data");
                return part ? response::ok(part->data) : response{http_code::bad_request};
            });
            routes.post("/echo", [](const request &req) { return response::ok(req.body()); });
        });
        auto base = app.start();
        client agent(base);
        auto first = agent.async_get("/api/files/42");
        auto second = agent.async_post("/api/echo", "posted", "text/plain");
        REQUIRE(first.get());
        CHECK(first.get()->body() == "answer:42");
        REQUIRE(second.get());
        CHECK(second.get()->body() == "posted");
        auto nested = agent.get("/api/files/a/b");
        REQUIRE(nested);
        CHECK(nested->body() == "a/b");
        bool header = false;
        for (auto &h: nested->headers()) {
            if (h.name == "X-Global") {
                header = true;
            }
        }
        CHECK(header);
        auto exact = agent.get("/api/files/static");
        REQUIRE(exact);
        CHECK(exact->body() == "fixed");
        auto denied = agent.get("/api/files/static", {{"X-Block", "1"}});
        REQUIRE(denied);
        CHECK(denied->status() == http_code::forbidden);
        request_target target;
        target.path("/api/upload");
        request outgoing("POST", rainy::utility::move(target));
        form_part part;
        part.name = "data";
        part.filename.emplace("test.bin");
        part.data = string("a\0b", 3);
        outgoing.multipart({part}, "Test42");
        auto uploaded = agent.async_send(rainy::utility::move(outgoing)).get();
        REQUIRE(uploaded);
        CHECK(uploaded->body() == part.data);
    }
#endif
}

#if RAINY_HAS_CXX20
TEST_CASE("HTTP background serving ends when its owner leaves scope", "[network-ext]") {
    rainy::foundation::coroutine::promise<std::error_code> finished;
    {
        server service;
        REQUIRE_FALSE(service.bind({"127.0.0.1", 0}));
        finished = service.async_serve();
    }
    for (int i = 0; i < 2000 && finished.is_pending(); ++i) {
        rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    REQUIRE_FALSE(finished.is_pending());
    auto error = finished.get();
    CHECK((!error || error == std::errc::not_connected));
}
#endif

#if RAINY_HAS_CXX20
namespace {
    TEST_CASE("Suspended handlers leave capacity for other requests", "[network-ext][reactor]") {
        for (auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            auto [gate, release, reject] = rainy::foundation::coroutine::promise<void>::make();
            rainy::core::concurrency::atomic<int> entered{0};
            server_options options;
            options.protocol = protocol;
            live_server app(options);
            app.service.get("/wait/{id}", [&](const request &req) -> task<response> {
                entered.fetch_add(1);
                co_await rainy::foundation::coroutine::await(gate);
                co_return response::ok(req.path_param("id"));
            });
            app.service.get("/fast", [](const request &) { return response::ok("fast"); });
            client_options config;
            config.protocol = protocol;
            config.timeout = std::chrono::seconds{8};
            client agent(app.start(), config);
            async_result waiting[16];
            for (auto &item: waiting) {
                item = agent.async_get("/wait/42");
            }
            auto eventually = [](auto ready) {
                auto end = std::chrono::steady_clock::now() + std::chrono::seconds{3};
                while (!ready() && std::chrono::steady_clock::now() < end) {
                    rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{2});
                }
                return ready();
            };
            const bool admitted = eventually([&] { return entered.load() == 16; });
            auto fast = agent.async_get("/fast");
            const bool bypassed = eventually([&] { return !fast.is_pending(); });
            release();
            CHECK(admitted);
            CHECK(bypassed);
            REQUIRE(fast.get());
            CHECK(fast.get()->body() == "fast");
            for (auto &item: waiting) {
                REQUIRE(item.get());
                CHECK(item.get()->body() == "42");
            }
        }
    }
}
#endif

#if RAINY_HAS_CXX20
namespace {
    TEST_CASE("HTTP async admission reports saturation and recovers", "[network-ext][reactor]") {
        auto [gate, release, reject] = rainy::foundation::coroutine::promise<void>::make();
        live_server app;
        app.service.get("/", [&](const request &) -> task<response> {
            co_await rainy::foundation::coroutine::await(gate);
            co_return response::ok("done");
        });
        client agent(app.start());
        async_result waiting[128];
        for (auto &item: waiting) {
            item = agent.async_get("/");
        }
        auto overflow = agent.async_get("/");
        const bool immediate = !overflow.is_pending();
        release();
        CHECK(immediate);
        CHECK(overflow.get().error() == std::errc::resource_unavailable_try_again);
        for (auto &item: waiting) {
            REQUIRE(item.get());
        }
        REQUIRE(agent.async_get("/").get());
    }
}
#endif

namespace {
    namespace transport = rainy::foundation::io::net::implements;
    using flag = rainy::core::concurrency::atomic<bool>;

    struct completion_probe {
        static inline thread_local unsigned notifications = 0;
        static inline thread_local unsigned fallback_waits = 0;
        static inline thread_local bool cancel_forwarded = false;

        completion_probe() {
            notifications = 0;
            fallback_waits = 0;
            cancel_forwarded = false;
        }

        static inline thread_local flag *cancel_next = nullptr;

        static rain_fn pump(transport::native_socket_t, short, transport::deadline, const flag *cancel,
                            const flag *completion) noexcept -> void {
            if (cancel_next) {
                cancel_forwarded = cancel == cancel_next;
                cancel_next->store(true);
                cancel_next = nullptr;
            }
            if (completion) {
                ++notifications;
                transport::drain_native(1);
            } else {
                ++fallback_waits;
                rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{1});
            }
        }
        transport::wait_hook previous = transport::exchange_wait_hook(pump);

        ~completion_probe() {
            cancel_next = nullptr;
            transport::exchange_wait_hook(previous);
        }
    };

#if RAINY_USING_WINDOWS
    struct wake_probe {
        HANDLE submitted = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        bool notified = false;
        static inline thread_local wake_probe *active = nullptr;

        static rain_fn wait(transport::native_socket_t, short, transport::deadline, const flag *, const flag *done) noexcept -> void {
            auto &probe = *active;
            if (done && !probe.notified) {
                SetEvent(probe.submitted);
                if (WaitForSingleObject(probe.wake, 2000) == WAIT_OBJECT_0) {
                    probe.notified = done->load();
                    return;
                }
            }

            // Still drain the actual operation if the expected notification was missing.
            transport::drain_native(1);
        }

        ~wake_probe() {
            if (wake) {
                CloseHandle(wake);
            }
            if (submitted) {
                CloseHandle(submitted);
            }
        }
    };

    TEST_CASE("A ready socket completes while other IOCP consumers remain active", "[native-io][reactor]") {
        using namespace std::chrono_literals;
        using rainy::foundation::concurrency::thread;
        transport::deadline_listener listener;
        transport::transport_address address;
        REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
        flag stop{false};
        transport::deadline_stream sender, receiver;
        sender.set_deadline(transport::after(2s));
        REQUIRE_FALSE(sender.connect(address.host, address.port));
        REQUIRE_FALSE(listener.accept(receiver, stop, transport::after(2s)));
        std::error_code error;
        REQUIRE(sender.write_some({"x", 1}, error) == 1);
        REQUIRE_FALSE(error);
        REQUIRE_FALSE(receiver.wait_readable(transport::after(2s), stop));

        // Keep other port consumers runnable, as when a reactor switches back to application work.
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        const auto count = (rainy::core::algorithm::min)(system.dwNumberOfProcessors, 32UL);
        rainy::core::concurrency::atomic<unsigned long> active{0};
        flag release{false};
        const auto limit = transport::after(3s);
        rainy::core::collections::vector<thread> workers;
        workers.reserve(count);
        for (unsigned long index = 0; index < count; ++index) {
            workers.emplace_back(thread::policy::auto_join, [&] {
                transport::drain_native(0);
                active.fetch_add(1);
                while (!release.load() && transport::clock::now() < limit) {
                    YieldProcessor();
                }
            });
        }
        while (active.load() < count && transport::clock::now() < limit) {
            rainy::foundation::concurrency::this_thread::yield();
        }

        completion_probe probe;
        const auto ready = receiver.wait_readable(transport::after(1s), stop);
        release.store(true);
        REQUIRE(active.load() == count);
        REQUIRE_FALSE(ready);
        CHECK(probe.notifications > 0);
        char byte = 0;
        receiver.set_deadline(transport::after(2s));
        REQUIRE(receiver.read_some({&byte, 1}, error) == 1);
        CHECK_FALSE(error);
        CHECK(byte == 'x');
    }

    TEST_CASE("A foreign IOCP waiter wakes the issuing thread before stream reuse", "[native-io][reactor]") {
        using namespace std::chrono_literals;
        transport::deadline_listener listener;
        transport::transport_address address;
        REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
        flag stop{false};
        transport::deadline_stream peer, stream;
        stream.set_deadline(transport::after(2s));
        REQUIRE_FALSE(stream.connect(address.host, address.port));
        REQUIRE_FALSE(listener.accept(peer, stop, transport::after(2s)));

        for (char expected: {'a', 'b'}) {
            wake_probe probe;
            REQUIRE(probe.submitted != nullptr);
            REQUIRE(probe.wake != nullptr);
            std::error_code sent;
            std::size_t written = 0;
            rainy::foundation::concurrency::thread waiter([&] {
                if (WaitForSingleObject(probe.submitted, 2000) == WAIT_OBJECT_0) {
                    peer.set_deadline(transport::after(2s));
                    written = peer.write_some({&expected, 1}, sent);
                    transport::drain_native(2000);
                }
            });

            char byte = 0;
            std::error_code error;
            stream.set_deadline(transport::after(2s));
            wake_probe::active = &probe;
            const auto previous = transport::exchange_wait_hook(wake_probe::wait);
            const auto owner = transport::exchange_native_wake(probe.wake);
            const auto received = stream.read_some({&byte, 1}, error);
            transport::exchange_native_wake(owner);
            transport::exchange_wait_hook(previous);
            wake_probe::active = nullptr;
            // Completion must permit owner teardown independently of waiter exit.
            const bool released = CloseHandle(probe.wake) != FALSE;
            if (released) {
                probe.wake = nullptr;
            }
            waiter.join();
            REQUIRE(released);

            REQUIRE_FALSE(sent);
            REQUIRE(written == 1);
            REQUIRE(probe.notified);
            REQUIRE_FALSE(error);
            REQUIRE(received == 1);
            CHECK(byte == expected);
        }
    }
#endif

    TEST_CASE("Synchronous fallback resumes after a read timeout", "[native-io]") {
        using namespace std::chrono_literals;
        transport::deadline_listener listener;
        transport::transport_address address;
        REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
        flag stop{false};
        transport::deadline_stream sender, receiver;
        sender.set_deadline(transport::after(2s));
        REQUIRE_FALSE(sender.connect(address.host, address.port));
        REQUIRE_FALSE(listener.accept(receiver, stop, transport::after(2s)));
        std::error_code error;
        char byte = 0;
        receiver.set_deadline(transport::after(30ms));
        CHECK(receiver.read_some({&byte, 1}, error) == 0);
        CHECK(error == std::errc::timed_out);
        receiver.set_deadline(transport::after(2s));
        REQUIRE(sender.write_some({"q", 1}, error) == 1);
        REQUIRE(receiver.read_some({&byte, 1}, error) == 1);
        CHECK_FALSE(error);
        CHECK(byte == 'q');
    }

    TEST_CASE("Deadline stream drains cancellation before the next receive", "[reactor][native-io]") {
        using namespace std::chrono_literals;
        transport::deadline_listener listener;
        transport::transport_address address;
        REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
        flag stop{false};
        transport::deadline_stream client_stream, peer;
        client_stream.set_cancel_flag(stop);
        client_stream.set_deadline(transport::after(2s));
        completion_probe probe;
        probe.notifications = 0;
        REQUIRE_FALSE(client_stream.connect(address.host, address.port));
        REQUIRE_FALSE(listener.accept(peer, stop, transport::after(2s)));
        peer.set_deadline(transport::after(2s));
        std::error_code error;
        char byte = 0;
        probe.cancel_next = &stop;
        CHECK(client_stream.read_some({&byte, 1}, error) == 0);
        CHECK(error == std::errc::operation_canceled);
        stop.store(false);
        client_stream.set_deadline(transport::after(30ms));
        CHECK(client_stream.read_some({&byte, 1}, error) == 0);
        CHECK(error == std::errc::timed_out);
        client_stream.set_deadline(transport::after(2s));
        REQUIRE(peer.write_some({"x", 1}, error) == 1);
        REQUIRE(client_stream.read_some({&byte, 1}, error) == 1);
        CHECK_FALSE(error);
        CHECK(byte == 'x');
        if (const auto unavailable = transport::native_completion_error()) {
            CAPTURE(unavailable.value());
            CHECK(probe.notifications == 0);
            CHECK(probe.fallback_waits > 0);
        } else {
            CHECK(probe.notifications > 0);
        }
    }

#if RAINY_HAS_CXX20
    TEST_CASE("Async HTTP recovers after a response deadline", "[reactor][native-io]") {
        auto [gate, release, reject] = rainy::foundation::coroutine::promise<void>::make();
        live_server app;
        app.service.get("/slow", [&](const request &) -> task<response> {
            co_await rainy::foundation::coroutine::await(gate);
            co_return response::ok("late");
        });
        app.service.get("/next", [](const request &) { return response::ok("next"); });
        client_options config;
        config.protocol = protocol_policy::http_1_1_only;
        config.timeout = std::chrono::milliseconds{350};
        client agent(app.start(), config);
        auto slow = agent.async_get("/slow");
        slow.wait();
        release();
        CHECK(slow.get().error() == std::errc::timed_out);
        auto next = agent.async_get("/next");
        REQUIRE(next.get());
        CHECK(next.get()->body() == "next");
    }
#endif
}

namespace {
    TEST_CASE("Cancelled accept and idle watches can be rearmed without losing data", "[reactor][native-io]") {
        using namespace std::chrono_literals;
        transport::deadline_listener listener;
        transport::transport_address address;
        REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
        flag stop{false};
        transport::deadline_stream peer, sender;
        completion_probe probe;
        probe.notifications = 0;
        probe.cancel_next = &stop;
        REQUIRE(listener.accept(peer, stop, transport::after(2s)) == std::errc::operation_canceled);
        if (const auto unavailable = transport::native_completion_error()) {
            CAPTURE(unavailable.value());
            CHECK(probe.notifications == 0);
            CHECK(probe.fallback_waits > 0);
        } else {
            CHECK(probe.notifications > 0);
        }
        stop.store(false);
        CHECK(listener.accept(peer, stop, transport::after(30ms)) == std::errc::timed_out);
        sender.set_deadline(transport::after(2s));
        REQUIRE_FALSE(sender.connect(address.host, address.port));
        REQUIRE_FALSE(listener.accept(peer, stop, transport::after(2s)));
        probe.cancel_next = &stop;
        CHECK(peer.wait_readable(transport::after(2s), stop) == std::errc::operation_canceled);
        stop.store(false);
        CHECK(peer.wait_readable(transport::after(30ms), stop) == std::errc::timed_out);
        std::error_code error;
        REQUIRE(sender.write_some({"z", 1}, error) == 1);
        REQUIRE_FALSE(peer.wait_readable(transport::after(2s), stop));
        peer.set_deadline(transport::after(2s));
        char byte = 0;
        REQUIRE(peer.read_some({&byte, 1}, error) == 1);
        CHECK(byte == 'z');
    }

#if RAINY_HAS_CXX20
    TEST_CASE("Idle connections leave workers available and drain on shutdown", "[reactor][native-io]") {
        using namespace std::chrono_literals;
        server_options config;
        config.idle_timeout = 30s;
        live_server app(config);
        app.service.get("/", [](const request &) { return response::ok("ready"); });
        auto base = app.start();
        transport::deadline_stream idle[24];
        for (auto &stream: idle) {
            stream.set_deadline(transport::after(2s));
            REQUIRE_FALSE(stream.connect("127.0.0.1", app.service.local_address().port));
        }
        client agent(base);
        auto reply = agent.async_get("/");
        REQUIRE(reply.get());
        CHECK(reply.get()->body() == "ready");
        const auto start = std::chrono::steady_clock::now();
        app.service.stop();
        app.done.wait();
        CHECK_FALSE(app.done.get());
        CHECK(std::chrono::steady_clock::now() - start < 2s);
        app.started = false;
    }
#endif
}

#if RAINY_HAS_CXX20
namespace {
    TEST_CASE("Concurrent HTTP hostname lookups complete through the resolver pool", "[reactor][resolver]") {
        live_server app;
        app.service.get("/", [](const request &) { return response::ok("resolved"); });
        app.start();
        char port[6];
        auto end = rainy::core::text::to_chars(port, port + 6, app.service.local_address().port);
        client_options options;
        options.protocol = protocol_policy::http_1_1_only;
        options.timeout = std::chrono::seconds{4};
        client agent("http://localhost:" + string(port, static_cast<std::size_t>(end.ptr - port)), options);
        async_result pending[12];
        for (auto &item: pending) {
            item = agent.async_get("/");
        }
        for (auto &item: pending) {
            CAPTURE(item.get().error());
            REQUIRE(item.get());
            CHECK(item.get()->body() == "resolved");
        }
    }
}
#endif

#if RAINY_HAS_CXX20
namespace {
    TEST_CASE("Shutdown drains transport before a late route resumes", "[reactor]") {
        using namespace std::chrono_literals;
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            auto [gate, release, reject] = rainy::foundation::coroutine::promise<void>::make();
            auto entered = rainy::core::memory::make_shared<flag>(false);
            auto resumed = rainy::core::memory::make_shared<rainy::core::concurrency::atomic<unsigned>>(0);
            server_options options;
            options.protocol = protocol;
            options.shutdown_timeout = 100ms;
            live_server app(options);
            app.service.get("/late/{id}", [gate, entered, resumed](const request &input) -> task<response> {
                entered->store(true);
                co_await rainy::foundation::coroutine::await(gate);
                if (input.path_param("id") == "42") {
                    resumed->fetch_add(1);
                }
                co_return response::ok("late");
            });
            client_options settings;
            settings.protocol = protocol;
            settings.timeout = 3s;
            client agent(app.start(), settings);
            const auto pending = agent.async_get("/late/42");
            const auto wait = [](auto ready) {
                const auto end = transport::after(2s);
                while (!ready() && transport::clock::now() < end) {
                    rainy::foundation::concurrency::this_thread::sleep_for(1ms);
                }
                return ready();
            };
            const bool started = wait([&] { return entered->load(); });
            app.service.stop();
            const bool stopped = wait([&] { return !app.done.is_pending(); });
            CHECK(resumed->load() == 0);
            release();
            REQUIRE(started);
            REQUIRE(stopped);
            CHECK_FALSE(app.done.get());
            app.started = false;
            REQUIRE(wait([&] { return resumed->load() != 0; }));
            REQUIRE(wait([&] { return !pending.is_pending(); }));
            CHECK_FALSE(pending.get());
            CHECK(resumed->load() == 1);
        }
    }

    TEST_CASE("HTTP async request survives client destruction while in flight", "[reactor]") {
        auto [gate, release, reject] = rainy::foundation::coroutine::promise<void>::make();
        rainy::core::concurrency::atomic<int> entered{0};
        live_server app;
        app.service.get("/wait", [&](const request &) -> task<response> {
            entered.fetch_add(1);
            co_await rainy::foundation::coroutine::await(gate);
            co_return response::ok("alive");
        });
        client_options config;
        config.protocol = protocol_policy::http_1_1_only;
        config.timeout = std::chrono::seconds{5};
        async_result pending;
        {
            client agent(app.start(), config);
            pending = agent.async_get("/wait");
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{3};
            while (entered.load() != 1 && std::chrono::steady_clock::now() < limit) {
                rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{2});
            }
            REQUIRE(entered.load() == 1);
        }
        release();
        const auto reply = pending.get();
        REQUIRE(reply);
        CHECK(reply->body() == "alive");
    }

    TEST_CASE("HTTP async connection refusal settles for both protocol policies", "[reactor]") {
        for (const auto protocol: {protocol_policy::http_1_1_only, protocol_policy::http_2_only}) {
            CAPTURE(static_cast<int>(protocol));
            transport::deadline_listener listener;
            transport::transport_address address;
            REQUIRE_FALSE(listener.bind({"127.0.0.1", 0}, address));
            REQUIRE(address.port != 0);
            listener.close();
            char digits[6];
            const auto converted = rainy::core::text::to_chars(digits, digits + sizeof(digits), address.port);
            client_options config;
            config.protocol = protocol;
            config.timeout = std::chrono::seconds{5};
            const auto url = "http://127.0.0.1:" + string(digits, static_cast<std::size_t>(converted.ptr - digits));
            client sync_agent(url, config);
            const auto sync_reply = sync_agent.get("/");
            client agent(url, config);
            const auto reply = agent.async_get("/").get();
            if (protocol == protocol_policy::http_1_1_only) {
                CHECK(sync_reply.error() == std::errc::not_connected);
                CHECK(reply.error() == std::errc::not_connected);
            } else {
                CHECK(sync_reply.error() == std::errc::connection_refused);
                CHECK(reply.error() == std::errc::connection_refused);
            }
        }
    }
}
#endif

#if RAINY_HAS_CXX20
namespace {
    TEST_CASE("HTTP/2 async single stream timeout keeps the connection usable", "[reactor]") {
        auto [gate, release, reject] = rainy::foundation::coroutine::promise<void>::make();
        rainy::core::concurrency::atomic<int> entered{0};
        server_options server_config;
        server_config.protocol = protocol_policy::http_2_only;
        live_server app(server_config);
        app.service.get("/slow", [&](const request &) -> task<response> {
            entered.fetch_add(1);
            co_await rainy::foundation::coroutine::await(gate);
            co_return response::ok("slow");
        });
        app.service.get("/fast", [](const request &) { return response::ok("fast"); });
        client_options config;
        config.protocol = protocol_policy::http_2_only;
        config.timeout = std::chrono::milliseconds{600};
        client agent(app.start(), config);
        const auto slow = agent.async_get("/slow");
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds{3};
        while (entered.load() != 1 && std::chrono::steady_clock::now() < limit) {
            rainy::foundation::concurrency::this_thread::sleep_for(std::chrono::milliseconds{2});
        }
        REQUIRE(entered.load() == 1);
        const auto fast = agent.async_get("/fast");
        const auto fast_reply = fast.get();
        REQUIRE(fast_reply);
        CHECK(fast_reply->body() == "fast");
        CHECK(slow.is_pending());
        const auto timed = slow.get();
        CHECK(timed.error() == std::errc::timed_out);
        release();
        const auto next = agent.async_get("/fast");
        const auto next_reply = next.get();
        REQUIRE(next_reply);
        CHECK(next_reply->body() == "fast");
    }

    TEST_CASE("Idle connections coexist with concurrent async HTTP requests", "[reactor][native-io]") {
        server_options config;
        config.idle_timeout = std::chrono::seconds{30};
        live_server app(config);
        app.service.get("/", [](const request &) { return response::ok("ready"); });
        const auto base = app.start();
        transport::deadline_stream idle[48];
        for (auto &stream: idle) {
            stream.set_deadline(transport::after(std::chrono::seconds{2}));
            REQUIRE_FALSE(stream.connect("127.0.0.1", app.service.local_address().port));
        }
        client_options options;
        options.protocol = protocol_policy::http_1_1_only;
        options.timeout = std::chrono::seconds{5};
        client agent(base, options);
        async_result pending[16];
        for (auto &item: pending) {
            item = agent.async_get("/");
        }
        for (auto &item: pending) {
            const auto reply = item.get();
            CAPTURE(reply.error());
            REQUIRE(reply);
            CHECK(reply->body() == "ready");
        }
        const auto start = std::chrono::steady_clock::now();
        app.service.stop();
        app.done.wait();
        CHECK_FALSE(app.done.get());
        CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds{2});
        app.started = false;
    }
}
#endif

namespace {
    TEST_CASE("HTTP/2 driver startup completion retires the session", "[reactor]") {
        using namespace std::chrono_literals;
        http2::connection session(true, 65536, 65536, 2s);
        CHECK(session.can_accept());
        CHECK_FALSE(session.closed());
        session.fail_start(std::make_error_code(std::errc::not_enough_memory));
        CHECK_FALSE(session.can_accept());
        CHECK(session.closed());
        request_target target;
        target.scheme("http").host("localhost").path("/");
        const auto reply = session.send(request("GET", target), transport::after(2s));
        CHECK(reply.error() == std::errc::not_enough_memory);
    }

    TEST_CASE("HTTP resolver saturation rejects excess hostname lookups and recovers", "[reactor][resolver]") {
        live_server app;
        app.service.get("/", [](const request &) { return response::ok("resolved"); });
        app.start();
        char port[6];
        const auto converted = rainy::core::text::to_chars(port, port + sizeof(port), app.service.local_address().port);
        const string port_text(port, static_cast<std::size_t>(converted.ptr - port));
        const auto server_port = app.service.local_address().port;
        constexpr std::size_t workers = 48;
        rainy::core::concurrency::atomic<std::size_t> ready{0};
        rainy::core::concurrency::atomic<bool> go{false};
        rainy::core::concurrency::atomic<std::size_t> overloaded{0};
        using namespace std::chrono_literals;
        using rainy::foundation::concurrency::thread;
        struct barrier {
            flag release{false};
            rainy::core::concurrency::atomic<unsigned> occupied{0};
        };
        auto gate = rainy::core::memory::make_shared<barrier>();
        rainy::core::collections::vector<thread> holders;
        rainy::core::collections::vector<thread> threads;
        holders.reserve(4);
        threads.reserve(workers);
        const auto end = transport::after(3s);
        for (unsigned i = 0; i < 4; ++i) {
            holders.emplace_back(thread::policy::auto_join, [gate, end] {
                transport::run_resolver_job(
                    [gate, end] {
                        gate->occupied.fetch_add(1);
                        while (!gate->release.load() && transport::clock::now() < end) {
                            rainy::foundation::concurrency::this_thread::sleep_for(1ms);
                        }
                    },
                    end, nullptr);
            });
        }
        while (gate->occupied.load() != 4 && transport::clock::now() < end) {
            rainy::foundation::concurrency::this_thread::sleep_for(1ms);
        }
        REQUIRE(gate->occupied.load() == 4);

        // A queued lookup must stop waiting without releasing its worker-owned state.
        {
            completion_probe probe;
            flag cancel{false};
            transport::deadline_stream lookup;
            lookup.set_deadline(transport::after(250ms));
            lookup.set_cancel_flag(cancel);
            probe.cancel_next = &cancel;
            CHECK(lookup.connect("localhost", server_port) == std::errc::operation_canceled);
            CHECK(probe.cancel_forwarded);
        }

        for (std::size_t i = 0; i < workers; ++i) {
            threads.emplace_back(thread::policy::auto_join, [&, end] {
                ready.fetch_add(1);
                while (!go.load() && transport::clock::now() < end) {
                    rainy::foundation::concurrency::this_thread::yield();
                }
                transport::deadline_stream wire;
                wire.set_deadline(transport::after(250ms));
                if (wire.connect("localhost", server_port) == std::errc::resource_unavailable_try_again) {
                    overloaded.fetch_add(1);
                }
            });
        }
        while (ready.load() != workers && transport::clock::now() < end) {
            rainy::foundation::concurrency::this_thread::sleep_for(1ms);
        }
        go.store(true);
        for (auto &thread: threads) {
            thread.join();
        }
        gate->release.store(true);
        for (auto &holder: holders) {
            holder.join();
        }
        CHECK(ready.load() == workers);
        CHECK(overloaded.load() > 0);
        client_options options;
        options.protocol = protocol_policy::http_1_1_only;
        options.timeout = std::chrono::seconds{2};
        client agent("http://localhost:" + port_text, options);
        const auto recovered = agent.get("/");
        REQUIRE(recovered);
        CHECK(recovered->body() == "resolved");
    }
}
