#include <../include/rainy/networking/http/http1/core.hpp>
#include <rainy/networking/http/http1/session.hpp>
#include <rainy/networking/http/http1/stream.hpp>

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <thread>

TEST_CASE("http1 request encoding") {
    using namespace rainy::networking::http;

    request_target target;
    target.scheme("http");
    target.host("example.test");
    target.path("/submit");
    target.query("kind=1");
    target.port(8080);
    request req{"POST", target};
    req.headers({{"Content-Type", "text/plain"}});
    req.body("hello");
    std::error_code error;
    const auto wire = http1::encode_request(req, error);
    REQUIRE_FALSE(error);
    REQUIRE(wire == "POST /submit?kind=1 HTTP/1.1\r\nContent-Type: text/plain\r\nHost: example.test:8080\r\n"
                    "Content-Length: 5\r\n\r\nhello");

    req.version(http_version::http_2);
    REQUIRE(http1::encode_request(req, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::protocol_not_supported));
}

TEST_CASE("http1 response encoding") {
    using namespace rainy::networking::http;

    response res{http_code::ok};
    res.headers({{"Content-Type", "text/plain"}});
    res.body("ok");
    std::error_code error;
    const auto wire = http1::encode_response(res, error);
    REQUIRE_FALSE(error);
    REQUIRE(wire == "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 2\r\n\r\nok");

    res.status(http_code::no_content);
    REQUIRE(http1::encode_response(res, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));
}

TEST_CASE("http1 response encoding follows method and status framing") {
    using namespace rainy::networking::http;
    std::error_code error;
    response reply{http_code::ok};
    reply.body("hello");
    REQUIRE(http1::encode_response(reply, "HEAD", error) == "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n");
    REQUIRE_FALSE(error);

    reply.body("");
    REQUIRE(http1::encode_response(reply, "CONNECT", error) == "HTTP/1.1 200 OK\r\n\r\n");
    REQUIRE_FALSE(error);

    reply.status(http_code::continue_);
    reply.headers({{"Content-Length", "0"}});
    REQUIRE(http1::encode_response(reply, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));

    reply.status(http_code::no_content);
    REQUIRE(http1::encode_response(reply, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));
}

TEST_CASE("http1 rejects invalid request lines and fields") {
    using namespace rainy::networking::http;

    request_target target;
    target.host("example.test");
    target.path("/");
    request req{"GET", target};
    std::error_code error;

    req.method("GET\r\nInjected");
    REQUIRE(http1::encode_request(req, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));

    req.method("GET");
    req.headers({{"X-Test", "ok\r\nInjected: value"}});
    REQUIRE(http1::encode_request(req, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));

    req.headers({{"Content-Length", "9"}});
    REQUIRE(http1::encode_request(req, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));
}

TEST_CASE("http1 parses an origin request and its authority") {
    using namespace rainy::networking::http;
    request message;
    std::size_t length{};
    bool chunked{};
    std::error_code error;
    REQUIRE(http1::parse_request_head("POST /submit?kind=1 HTTP/1.1\r\nHost: example.test:8080\r\n"
                                           "Content-Length: 5\r\nContent-Type: text/plain\r\n\r\n",
                                           message, length, chunked, error));
    REQUIRE_FALSE(error);
    REQUIRE(message.method() == "POST");
    REQUIRE(message.target().host() == "example.test");
    REQUIRE(message.target().port() == 8080);
    REQUIRE(message.target().path() == "/submit");
    REQUIRE(message.target().query() == "kind=1");
    REQUIRE(message.headers().size() == 3);
    REQUIRE(length == 5);
    REQUIRE_FALSE(chunked);
}

TEST_CASE("http1 handles all request target forms") {
    using namespace rainy::networking::http;
    request message;
    std::size_t length{};
    bool chunked{};
    std::error_code error;

    REQUIRE(http1::parse_request_head("GET http://example.test/a?q=1 HTTP/1.1\r\nHost: ignored.test\r\n\r\n", message, length,
                                           chunked, error));
    CHECK(message.target().form() == request_target_form::absolute);
    CHECK(message.target().scheme() == "http");
    CHECK(message.target().host() == "example.test");
    CHECK(message.target().path() == "/a");
    CHECK(message.target().query() == "q=1");
    REQUIRE(http1::encode_request(message, error) == "GET http://example.test/a?q=1 HTTP/1.1\r\nHost: example.test\r\n\r\n");

    REQUIRE(http1::parse_request_head("OPTIONS * HTTP/1.1\r\nHost: \r\n\r\n", message, length, chunked, error));
    CHECK(message.target().form() == request_target_form::asterisk);
    CHECK(message.target().path() == "*");

    REQUIRE(http1::parse_request_head("CONNECT example.test:443 HTTP/1.1\r\nHost: example.test:443\r\n\r\n", message, length,
                                           chunked, error));
    CHECK(message.target().form() == request_target_form::authority);
    CHECK(message.target().host() == "example.test");
    CHECK(message.target().port() == 443);
    message.body("invalid");
    CHECK(http1::encode_request(message, error).empty());
    CHECK(error == std::make_error_code(std::errc::invalid_argument));
}

TEST_CASE("http1 parses response framing and rejects conflicting lengths") {
    using namespace rainy::networking::http;
    response message;
    std::size_t length{};
    http1::response_framing framing{};
    std::error_code error;
    REQUIRE(http1::parse_response_head("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n", message, length, framing, "GET", error));
    REQUIRE_FALSE(error);
    REQUIRE(message.status() == http_code::ok);
    REQUIRE(length == 4);
    REQUIRE(framing == http1::response_framing::content_length);

    REQUIRE(http1::parse_response_head("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\n", message, length, framing, "HEAD", error));
    REQUIRE(framing == http1::response_framing::none);

    REQUIRE(http1::parse_response_head("HTTP/1.1 200 OK\r\nTransfer-Encoding: Chunked\r\n\r\n", message, length, framing, "GET",
                                            error));
    REQUIRE(framing == http1::response_framing::chunked);

    REQUIRE(http1::parse_response_head("HTTP/1.1 200 OK\r\n\r\n", message, length, framing, "GET", error));
    REQUIRE(framing == http1::response_framing::close_delimited);
    REQUIRE(
        http1::parse_response_head("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n\r\n", message, length, framing, "GET", error));
    REQUIRE(framing == http1::response_framing::close_delimited);
    REQUIRE(http1::parse_response_head("HTTP/1.1 200 OK\r\n\r\n", message, length, framing, "CONNECT", error));
    REQUIRE(framing == http1::response_framing::tunnel);

    REQUIRE(http1::parse_response_head("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip\r\n"
                                            "Content-Length: 9\r\n\r\n",
                                            message, length, framing, "CONNECT", error));
    REQUIRE(framing == http1::response_framing::tunnel);

    REQUIRE_FALSE(http1::parse_response_head("HTTP/1.1 200\r\n\r\n", message, length, framing, "GET", error));
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));
    REQUIRE_FALSE(http1::parse_response_head("HTTP/1.1 200 \x01\r\n\r\n", message, length, framing, "GET", error));
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));

    REQUIRE_FALSE(http1::parse_response_head("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
                                                  "Content-Length: 4\r\n\r\n",
                                                  message, length, framing, "GET", error));
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));

    REQUIRE_FALSE(http1::parse_response_head("HTTP/1.1 204 No Content\r\nContent-Length: 1\r\n\r\n", message, length, framing,
                                                  "GET", error));
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));
}

TEST_CASE("http1 encodes chunked bodies") {
    using namespace rainy::networking::http;
    request_target target;
    target.host("example.test");
    target.path("/");
    request outgoing{"POST", target};
    outgoing.headers({{"Transfer-Encoding", "chunked"}});
    outgoing.body("hello");
    std::error_code error;
    REQUIRE(http1::encode_request(outgoing, error) ==
            "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\nHost: example.test\r\n\r\n5\r\nhello\r\n0\r\n\r\n");
    REQUIRE_FALSE(error);

    outgoing.headers({{"Transfer-Encoding", "chunked"}, {"Content-Length", "5"}});
    REQUIRE(http1::encode_request(outgoing, error).empty());
    REQUIRE(error == std::make_error_code(std::errc::invalid_argument));

    response reply{http_code::ok};
    reply.headers({{"Transfer-Encoding", "chunked"}});
    reply.body("world");
    REQUIRE(http1::encode_response(reply, error) ==
            "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nworld\r\n0\r\n\r\n");
    REQUIRE_FALSE(error);
}

TEST_CASE("http1 validates chunk sizes") {
    using namespace rainy::networking::http;
    std::size_t length{};
    REQUIRE(http1::parse_chunk_size("a;note=one", length));
    REQUIRE(length == 10);
    REQUIRE(http1::parse_chunk_size("A;note=\"one;two\"", length));
    REQUIRE(length == 10);
    REQUIRE_FALSE(http1::parse_chunk_size("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF", length));
    REQUIRE_FALSE(http1::parse_chunk_size("g", length));
    REQUIRE_FALSE(http1::parse_chunk_size("a;=one", length));
    REQUIRE_FALSE(http1::parse_chunk_size("a;note=\"unfinished", length));
    REQUIRE_FALSE(http1::parse_chunk_size("", length));
}

TEST_CASE("http1 client and server exchange over TCP") {
    using namespace rainy::networking::http;
    namespace ip = rainy::foundation::io::net::ip;

    rainy::foundation::io::io_context context;
    ip::tcp::acceptor acceptor{context, ip::tcp::v4()};
    std::error_code error;
    acceptor.bind(ip::tcp::endpoint{ip::address_v4::loopback(), 0}, error);
    REQUIRE_FALSE(error);
    acceptor.listen(1, error);
    REQUIRE_FALSE(error);
    const auto endpoint = acceptor.local_endpoint(error);
    REQUIRE_FALSE(error);

    request received;
    request received_next;
    std::error_code server_error;
    std::thread server_thread([&] {
        auto stream = acceptor.accept(server_error);
        if (server_error) {
            return;
        }
        http1::server connection{stream};
        received = connection.receive(server_error);
        if (server_error) {
            return;
        }
        response reply{http_code::ok};
        reply.headers({{"Transfer-Encoding", "chunked"}});
        reply.body("world");
        connection.send(reply, server_error);
        if (server_error) {
            return;
        }
        received_next = connection.receive(server_error);
        if (server_error) {
            return;
        }
        http1::write_wire(stream,
                               "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
                               "5;note=one\r\nagain\r\n0\r\nX-Final: yes\r\n\r\n",
                               server_error);
    });

    http1::tcp_stream stream{context, ip::tcp::v4()};
    stream.connect(endpoint, error);
    if (!error) {
        request_target target;
        target.host("127.0.0.1");
        target.path("/hello");
        request outgoing{"POST", target};
        outgoing.headers({{"Transfer-Encoding", "chunked"}});
        outgoing.body("hello");
        http1::client connection{stream};
        const auto reply = connection.exchange(outgoing, error);
        if (!error) {
            CHECK(reply.status() == http_code::ok);
            CHECK(reply.body() == "world");
            CHECK(reply.headers().size() == 1);
            if (!reply.headers().empty()) {
                CHECK(reply.headers().front().name == "Content-Length");
                CHECK(reply.headers().front().value == "5");
            }
            outgoing.body("next");
            const auto next_reply = connection.exchange(outgoing, error);
            if (!error) {
                CHECK(next_reply.body() == "again");
            }
        }
    }
    server_thread.join();
    REQUIRE_FALSE(error);
    REQUIRE_FALSE(server_error);
    CHECK(received.method() == "POST");
    CHECK(received.target().host() == "127.0.0.1");
    CHECK(received.target().path() == "/hello");
    CHECK(received.body() == "hello");
    REQUIRE(received.headers().size() == 2);
    CHECK(received.headers().back().name == "Content-Length");
    CHECK(received.headers().back().value == "5");
    CHECK(received_next.body() == "next");
}

TEST_CASE("http1 HEAD and CONNECT preserve message boundaries") {
    using namespace rainy::networking::http;
    namespace ip = rainy::foundation::io::net::ip;

    rainy::foundation::io::io_context context;
    ip::tcp::acceptor acceptor{context, ip::tcp::v4()};
    std::error_code error;
    acceptor.bind(ip::tcp::endpoint{ip::address_v4::loopback(), 0}, error);
    REQUIRE_FALSE(error);
    acceptor.listen(1, error);
    REQUIRE_FALSE(error);
    const auto endpoint = acceptor.local_endpoint(error);
    REQUIRE_FALSE(error);

    std::error_code server_error;
    std::thread server_thread([&] {
        auto peer = acceptor.accept(server_error);
        if (server_error) {
            return;
        }
        http1::server session{peer};
        session.receive(server_error);
        if (server_error) {
            return;
        }
        response head_reply{http_code::ok};
        head_reply.body("hidden");
        session.send(head_reply, server_error);
        if (server_error) {
            return;
        }
        session.receive(server_error);
        if (server_error) {
            return;
        }
        session.send(response{http_code::ok}, server_error);
        if (!server_error) {
            http1::write_wire(peer, "PONG", server_error);
        }
    });

    http1::tcp_stream stream{context, ip::tcp::v4()};
    stream.connect(endpoint, error);
    if (!error) {
        request_target target;
        target.host("127.0.0.1");
        target.path("/");
        http1::client session{stream};
        request head_request{"HEAD", target};
        const auto head_reply = session.exchange(head_request, error);
        if (!error) {
            CHECK(head_reply.body().empty());
            CHECK(head_reply.headers().size() == 1);
            if (!head_reply.headers().empty()) {
                CHECK(head_reply.headers().front().value == "6");
            }
            target.path("");
            target.port(443);
            target.form(request_target_form::authority);
            request connect_request{"CONNECT", target};
            const auto connect_reply = session.exchange(connect_request, error);
            if (!error) {
                CHECK(connect_reply.status() == http_code::ok);
                char tunnel_data[4]{};
                const auto count = rainy::foundation::io::read(stream, rainy::foundation::io::mutable_buffer{tunnel_data, 4}, error);
                CHECK(count == 4);
                CHECK((rainy::core::text::string_view{tunnel_data, 4} == "PONG"));
            }
        }
    }
    server_thread.join();
    REQUIRE_FALSE(error);
    REQUIRE_FALSE(server_error);
}

TEST_CASE("http1 client reads a close-delimited response") {
    using namespace rainy::networking::http;
    namespace ip = rainy::foundation::io::net::ip;

    rainy::foundation::io::io_context context;
    ip::tcp::acceptor acceptor{context, ip::tcp::v4()};
    std::error_code error;
    acceptor.bind(ip::tcp::endpoint{ip::address_v4::loopback(), 0}, error);
    REQUIRE_FALSE(error);
    acceptor.listen(1, error);
    REQUIRE_FALSE(error);
    const auto endpoint = acceptor.local_endpoint(error);
    REQUIRE_FALSE(error);

    std::error_code server_error;
    std::thread server_thread([&] {
        auto peer = acceptor.accept(server_error);
        if (server_error) {
            return;
        }
        http1::server session{peer};
        session.receive(server_error);
        if (server_error) {
            return;
        }
        http1::write_wire(peer, "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\nhello", server_error);
        std::error_code close_error;
        peer.close(close_error);
    });

    http1::tcp_stream stream{context, ip::tcp::v4()};
    stream.connect(endpoint, error);
    if (!error) {
        request_target target;
        target.host("127.0.0.1");
        target.path("/");
        request outgoing{"GET", target};
        http1::client session{stream};
        const auto reply = session.exchange(outgoing, error);
        if (!error) {
            CHECK(reply.body() == "hello");
            session.exchange(outgoing, error);
            CHECK(error == std::make_error_code(std::errc::not_connected));
            error.clear();
        }
    }
    server_thread.join();
    REQUIRE_FALSE(error);
    REQUIRE_FALSE(server_error);
}

TEST_CASE("http1 server rejects malformed requests on the wire") {
    using namespace rainy::networking::http;
    namespace ip = rainy::foundation::io::net::ip;

    rainy::foundation::io::io_context context;
    ip::tcp::acceptor acceptor{context, ip::tcp::v4()};
    std::error_code error;
    acceptor.bind(ip::tcp::endpoint{ip::address_v4::loopback(), 0}, error);
    REQUIRE_FALSE(error);
    acceptor.listen(3, error);
    REQUIRE_FALSE(error);
    const auto endpoint = acceptor.local_endpoint(error);
    REQUIRE_FALSE(error);

    const std::array requests = {"GET / HTTP/1.1\r\n\r\n", "POST / HTTP/1.1\r\nHost: example.test\r\nTransfer-Encoding: gzip\r\n\r\n",
                                 "POST / HTTP/1.1\r\nHost: example.test\r\nTransfer-Encoding: chunked\r\n\r\nZ\r\n"};
    const std::array responses = {"HTTP/1.1 400 Bad Request\r\n", "HTTP/1.1 501 Not Implemented\r\n", "HTTP/1.1 400 Bad Request\r\n"};
    std::array<std::error_code, 3> server_errors;
    std::thread server_thread([&] {
        for (auto &server_error: server_errors) {
            auto peer = acceptor.accept(server_error);
            if (server_error) {
                return;
            }
            http1::server session{peer};
            session.receive(server_error);
        }
    });

    for (std::size_t index = 0; index < 3; ++index) {
        http1::tcp_stream stream{context, ip::tcp::v4()};
        stream.connect(endpoint, error);
        if (error) {
            break;
        }
        http1::write_wire(stream, requests.at(index), error);
        if (error) {
            break;
        }
        http1::reader reader;
        const auto head = reader.head(stream, error);
        if (error) {
            break;
        }
        CHECK(head.find(responses.at(index)) == 0);
        CHECK(head.find("Connection: close\r\n") != rainy::core::text::string::npos);
    }
    server_thread.join();
    REQUIRE_FALSE(error);
    CHECK(server_errors[0] == std::make_error_code(std::errc::invalid_argument));
    CHECK(server_errors[1] == std::make_error_code(std::errc::protocol_not_supported));
    CHECK(server_errors[2] == std::make_error_code(std::errc::invalid_argument));
}
