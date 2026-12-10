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
#include <rainy/networking/http/implements/body.hpp>

namespace rainy::networking::http::implements {
    std::error_code pull_body(body_source &source, core::text::string &buffer, std::size_t maximum) noexcept {
        buffer.clear();
        try {
            if (const auto error = source(buffer, maximum)) {
                return error;
            }
            return buffer.size() > maximum ? std::make_error_code(std::errc::message_size) : std::error_code{};
        } catch (...) {
            return std::make_error_code(std::errc::io_error);
        }
    }

    std::error_code push_body(body_sink &sink, core::text::string_view bytes) noexcept {
        if (!sink || bytes.empty()) {
            return {};
        }
        try {
            return sink(bytes);
        } catch (...) {
            return std::make_error_code(std::errc::io_error);
        }
    }

    bool body_access::upload(const request &value) noexcept {
        return value.body_stream_ && !value.body_stream_->incoming;
    }

    body_source body_access::take(const request &value) {
        if (!upload(value)) {
            return {};
        }
        foundation::concurrency::unique_lock lock(value.body_stream_->mutex);
        return utility::exchange(value.body_stream_->next, nullptr);
    }

    body_source body_access::take(const response &value) {
        if (!value.body_stream_) {
            return {};
        }
        foundation::concurrency::unique_lock lock(value.body_stream_->mutex);
        return utility::exchange(value.body_stream_->next, nullptr);
    }

    core::memory::shared_ptr<body_stream> body_access::attach(request &value, body_source source) {
        value.body_.clear();
        value.body_stream_ = core::memory::make_shared<body_stream>(utility::move(source), true);
        return value.body_stream_;
    }

    std::error_code body_access::consume(const core::memory::shared_ptr<body_stream> &state, const request *owner, body_sink &sink) {
        if (!state || !state->incoming) {
            return {};
        }
        foundation::concurrency::unique_lock lock(state->mutex);
        if (state->consumer && state->consumer != owner) {
            return {};
        }
        if (state->consuming) {
            return std::make_error_code(std::errc::operation_in_progress);
        }
        state->consumer = owner;
        state->consuming = true;
        core::text::string buffer;
        while (state->next) {
            auto error = pull_body(state->next, buffer, body_block_size);
            if (!error && !buffer.empty()) {
                lock.unlock();
                error = push_body(sink, buffer);
                lock.lock();
            }
            if (error || buffer.empty()) {
                state->next = nullptr;
                state->error = error;
                break;
            }
        }
        state->consuming = false;
        return state->error;
    }

    void body_access::expire(const core::memory::shared_ptr<body_stream> &state) noexcept {
        if (state) {
            foundation::concurrency::unique_lock lock(state->mutex);
            state->next = nullptr;
        }
    }

    std::error_code body_access::error(const core::memory::shared_ptr<body_stream> &state) noexcept {
        if (!state) {
            return {};
        }
        foundation::concurrency::unique_lock lock(state->mutex);
        return state->error;
    }
}
