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
#include <rainy/networking/websocket/implements/h1_transport.hpp>

namespace rainy::networking::websocket::implements {
    h1_transport::h1_transport(foundation::io::net::implements::deadline_stream &wire) noexcept : wire_(wire) {}
    std::size_t h1_transport::read_some(foundation::io::mutable_buffer buffer, std::error_code &error) {
        return wire_.read_some(buffer, error);
    }
    std::size_t h1_transport::write_some(foundation::io::const_buffer buffer, std::error_code &error) {
        return wire_.write_some(buffer, error);
    }
    void h1_transport::set_deadline(deadline limit) noexcept { wire_.set_deadline(limit); }
    void h1_transport::set_cancel_flag(const core::concurrency::atomic<bool> &stop) noexcept { wire_.set_cancel_flag(stop); }
    void h1_transport::close_write() noexcept {}
    void h1_transport::finish(bool graceful) noexcept {
        if (graceful) {
            wire_.close();
        } else {
            wire_.abort();
        }
    }
    void h1_transport::interrupt() noexcept { wire_.interrupt(); }
}
