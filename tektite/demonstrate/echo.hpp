#pragma once
#include <rainy/networking/http/server.hpp>

namespace rainy::demo {
    inline networking::http::response echo_text(core::text::string_view body) {
        networking::http::response res;
        res.status(networking::http::http_code::ok);
        res.header("Content-Type", "text/plain; charset=utf-8");
        res.body(body);
        return res;
    }

    inline networking::http::response echo_post(const networking::http::request &req) {
        return echo_text(req.body() + "\n");
    }

    inline networking::http::response echo_get(const networking::http::request &req) {
        return echo_text("method=" + req.method() + " path=" + req.target().path() + " query=" + req.target().query() + "\n");
    }
}
