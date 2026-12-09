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
#include <rainy/networking/http/implements/http1/connection.hpp>
#include <rainy/networking/http/implements/http1/core.hpp>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("HTTP/1 reader releases pre-read bytes after an upgrade") {
    rainy::networking::http::http1::connection stream;
    constexpr rainy::core::text::string_view header = "HTTP/1.1 101 Switching Protocols\r\n\r\n";
    constexpr char next_protocol_bytes[] = "\x81\x02\0!";
    rainy::core::text::string wire(header);
    wire.append(next_protocol_bytes, sizeof(next_protocol_bytes) - 1);

    std::error_code error;
    const auto head = stream.input.head(stream, error, 1024, wire);
    REQUIRE_FALSE(error);
    CHECK(rainy::core::text::string_view{head} == header);
    CHECK(stream.input.buffered());
    const auto released = stream.input.release_buffered();
    CHECK(released == rainy::core::text::string(next_protocol_bytes, sizeof(next_protocol_bytes) - 1));
    CHECK_FALSE(stream.input.buffered());
    CHECK(stream.input.release_buffered().empty());
}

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
