#include <rainy/core/platform.hpp>
#include "echo.hpp"
#include <iostream>

int main() {
    rainy::networking::http::server_options opts;
    opts.protocol = rainy::networking::http::protocol_policy::automatic;
    opts.request_timeout = std::chrono::milliseconds{30000};
    opts.max_request_body_size = 16u * 1024u * 1024u;

    rainy::networking::http::server server(opts);
    server.post("/echo", rainy::demo::echo_post);
    server.get("/echo", rainy::demo::echo_get);

    rainy::networking::http::address bind_addr{"127.0.0.1", 9178};
    if (auto ec = server.listen_and_serve(bind_addr)) {
        std::cerr << "server error: " << ec.message() << "\n";
        return 1;
    }
    return 0;
}
