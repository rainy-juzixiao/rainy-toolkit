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
#ifndef RAINY_NETWORKING_HTTP_SSE_HPP
#define RAINY_NETWORKING_HTTP_SSE_HPP
#include <chrono>
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/memory/nebula_ptr.hpp>
#include <rainy/core/text/string.hpp>
#include <system_error>

/**
 * \lang english
 * @brief Encodes and decodes server-sent events.
 *
 * @brief The codec operates on bytes from a streaming HTTP body.
 *
 * \lang simp-chinese
 * @brief 编解码服务器发送事件。
 *
 * @brief 编解码器处理 HTTP 流式 body 中的字节。
 */
namespace rainy::networking::http::sse {
    /**
     * \lang english
     * @brief Media type for server-sent events.
     *
     * @brief Use this value in Accept or Content-Type headers.
     *
     * \lang simp-chinese
     * @brief 服务器发送事件的媒体类型。
     *
     * @brief 可用于 Accept 或 Content-Type 请求头或响应头。
     */
    inline constexpr core::text::string_view content_type = "text/event-stream";

    /**
     * \lang english
     * @brief Represents one server-sent event.
     *
     * @brief An empty type denotes the default message event.
     *
     * \lang simp-chinese
     * @brief 表示一条服务器发送事件。
     *
     * @brief 类型为空时表示默认的 message 事件。
     */
    struct event {
        /**
         * \lang english
         * @brief Event type.
         *
         * @brief The encoder omits an empty type.
         *
         * \lang simp-chinese
         * @brief 事件类型。
         *
         * @brief 编码器省略空类型。
         */
        core::text::string type;

        /**
         * \lang english
         * @brief Event payload.
         *
         * @brief The encoder writes one data field per LF-separated line of a nonempty payload.
         *
         * \lang simp-chinese
         * @brief 事件数据。
         *
         * @brief 非空数据按 LF 拆分，每行编码为一个 data 字段。
         */
        core::text::string data;

        /**
         * \lang english
         * @brief Event identifier.
         *
         * @brief The encoder omits an empty identifier.
         *
         * \lang simp-chinese
         * @brief 事件标识符。
         *
         * @brief 编码器省略空标识符。
         */
        core::text::string id;

        /**
         * \lang english
         * @brief Reconnection delay in milliseconds.
         *
         * @brief The encoder omits a zero delay.
         *
         * \lang simp-chinese
         * @brief 重连延迟，以毫秒计。
         *
         * @brief 编码器省略零延迟。
         */
        std::chrono::milliseconds retry{0};
    };

    /**
     * \lang english
     * @brief Serializes one event into the event-stream wire format.
     *
     * @brief Returns invalid_argument for CR, LF or NUL in type or id, or for a negative retry.
     *
     * \lang simp-chinese
     * @brief 将一条事件序列化为 event-stream 线格式。
     *
     * @brief 类型或标识符含 CR、LF 或 NUL，或重连延迟为负时，返回 invalid_argument。
     */
    RAINY_TOOLKIT_API core::text::string encode(const event &value, std::error_code &error);

    /**
     * \lang english
     * @brief Incrementally decodes an event stream.
     *
     * @brief Feed chunks in arrival order. Each decoder handles one stream at a time and is not thread-safe.
     *
     * \lang simp-chinese
     * @brief 增量解码事件流。
     *
     * @brief 按到达顺序传入数据块。每个解码器一次处理一条流，且非线程安全。
     */
    class RAINY_TOOLKIT_API decoder {
    public:
        /**
         * \lang english
         * @brief Creates a decoder with a per-event byte limit.
         *
         * @brief The limit counts line contents between blank lines, excluding line endings and the initial BOM.
         *
         * \lang simp-chinese
         * @brief 创建带单事件字节上限的解码器。
         *
         * @brief 上限统计两个空行之间的行内容，不含行分隔符与流首 BOM。
         */
        explicit decoder(std::size_t max_event_size = 1024u * 1024u);

        /**
         * \lang english
         * @brief Releases decoder state.
         *
         * @brief Any undispatched event is discarded.
         *
         * \lang simp-chinese
         * @brief 释放解码器状态。
         *
         * @brief 丢弃尚未派发的事件。
         */
        ~decoder();

        /**
         * \lang english
         * @brief Consumes bytes and appends every completed event to out.
         *
         * @brief A size violation reports message_size and persists until reset.
         *
         * \lang simp-chinese
         * @brief 消费字节并将每条完整事件追加到 out。
         *
         * @brief 超限时报告 message_size，错误持续到 reset。
         */
        void feed(core::text::string_view bytes, core::collections::vector<event> &out, std::error_code &error);

        /**
         * \lang english
         * @brief Discards incomplete trailing data at the end of the stream.
         *
         * @brief Completed id and retry fields remain available in the decoder state.
         *
         * \lang simp-chinese
         * @brief 在流结束时丢弃不完整的尾部数据。
         *
         * @brief 保留已解析的 id 和 retry 字段。
         */
        void finish() noexcept;

        /**
         * \lang english
         * @brief Returns the most recent valid id field, or an empty view.
         *
         * @brief The view is valid until the id changes, the decoder resets, or it is destroyed.
         *
         * \lang simp-chinese
         * @brief 返回最近的有效 id 字段，缺失时返回空视图。
         *
         * @brief 视图在 id 更新、解码器重置或销毁前有效。
         */
        RAINY_NODISCARD core::text::string_view last_event_id() const noexcept;

        /**
         * \lang english
         * @brief Clears stream state for reuse.
         *
         * @brief The configured byte limit is retained.
         *
         * \lang simp-chinese
         * @brief 清除流状态，以便复用解码器。
         *
         * @brief 保留已配置的字节上限。
         */
        void reset() noexcept;

    private:
        struct state;
        core::memory::nebula_ptr<state> state_;
    };
}
#endif
