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
#ifndef RAINY_NETWORKING_HTTP_OPTIONS_HPP
#define RAINY_NETWORKING_HTTP_OPTIONS_HPP
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <rainy/core/text/string.hpp>

#ifndef RAINY_HAS_COMPRESSION
#define RAINY_HAS_COMPRESSION 0
#endif

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Selects the permitted HTTP versions.
     *
     * @brief Automatic mode selects between HTTP/1.1 and HTTP/2.
     *
     * \lang simp-chinese
     * @brief 选择允许使用的 HTTP 版本。
     *
     * @brief 自动模式在 HTTP/1.1 和 HTTP/2 之间选择。
     */
    enum class protocol_policy {
        automatic,
        http_1_1_only,
        http_2_only,
        /**
         * \lang english
         * @brief Requires HTTP/3 from the optional backend.
         *
         * \lang simp-chinese
         * @brief 要求使用可选后端提供的 HTTP/3。
         */
        http_3_only
    };

    /**
     * \lang english
     * @brief Identifies an HTTP endpoint.
     *
     * @brief When binding a server, port zero requests an available port.
     *
     * \lang simp-chinese
     * @brief 标识 HTTP 端点。
     *
     * @brief 服务端绑定时，端口为零表示请求分配可用端口。
     */
    struct address {
        core::text::string host;
        std::uint16_t port{0};
    };

    /**
     * \lang english
     * @brief Tunes the HTTP/2 SETTINGS an endpoint advertises.
     *
     * @brief Defaults match the settings the library sent before these options existed: 100 concurrent streams,
     * the 65535-octet protocol default initial stream window, a 4096-octet HPACK table, and the 16384-octet
     * protocol default maximum frame size.
     *
     * \lang simp-chinese
     * @brief 调整端点公布的 HTTP/2 SETTINGS。
     *
     * @brief 默认值与此前实际发送的设置一致：100 个并发流、协议默认的 65535 字节初始流窗口、4096 字节 HPACK 表
     * 以及协议默认的 16384 字节最大帧大小。
     */
    struct http2_options {
        /**
         * \lang english
         * @brief SETTINGS_MAX_CONCURRENT_STREAMS advertised by this endpoint. Zero refuses peer-initiated streams.
         *
         * \lang simp-chinese
         * @brief 此端点公布的 SETTINGS_MAX_CONCURRENT_STREAMS。零表示拒绝对端发起的新流。
         */
        std::uint32_t max_concurrent_streams{100};
        /**
         * \lang english
         * @brief SETTINGS_INITIAL_WINDOW_SIZE for streams this endpoint receives. Valid values are 0 to 2147483647.
         * At zero, accepting headers grants the first block of receive credit with WINDOW_UPDATE.
         *
         * \lang simp-chinese
         * @brief 此端点接收方的 SETTINGS_INITIAL_WINDOW_SIZE。合法配置值为 0 到 2147483647。
         * 初值为零时，接收并校验首部后通过 WINDOW_UPDATE 授予第一个数据块的额度。
         */
        std::uint32_t initial_window_size{65535};
        /**
         * \lang english
         * @brief SETTINGS_HEADER_TABLE_SIZE advertised by this endpoint. Zero disables the decoder's dynamic table.
         *
         * \lang simp-chinese
         * @brief 此端点公布的 SETTINGS_HEADER_TABLE_SIZE。零表示禁用解码器的动态表。
         */
        std::uint32_t header_table_size{4096};
        /**
         * \lang english
         * @brief SETTINGS_MAX_FRAME_SIZE for frames this endpoint accepts. Valid values are 16384 to 16777215.
         *
         * \lang simp-chinese
         * @brief 此端点接收帧的 SETTINGS_MAX_FRAME_SIZE。合法值为 16384 到 16777215。
         */
        std::uint32_t max_frame_size{16384};
    };

    /**
     * \lang english
     * @brief A read-only copy of the HTTP/2 statistics owned by a client or server instance.
     *
     * @brief active_connections and active_streams are instantaneous gauges. completed_streams, failed_streams,
     * bytes_sent, and bytes_received are cumulative since the instance was created and never reset. An open stream
     * has an assigned identifier and remains active through the final write. Queued requests without an identifier
     * do not count as streams. completed_streams counts streams that
     * closed without an error. failed_streams counts streams that closed with an error, were reset, or were aborted
     * by connection shutdown, each exactly once. bytes_sent and bytes_received count HTTP/2 wire bytes read from or
     * written to the connection stream: frame headers, frame payloads, and the 24-octet client connection preface.
     * TLS record overhead is excluded because TLS decryption happens beneath this connection.
     *
     * \lang simp-chinese
     * @brief 客户端或服务端实例持有的 HTTP/2 统计的只读副本。
     *
     * @brief active_connections 与 active_streams 是瞬时量。completed_streams、failed_streams、bytes_sent 与
     * bytes_received 自实例创建起累计且不会重置。流从分配标识起计入活跃数，直至关闭且末帧写完。
     * 未分配标识的排队请求不计入流统计。
     * completed_streams 统计无错误关闭的流；failed_streams 统计因错误关闭、被重置或因连接关闭而中止的流，每个流只计一次。
     * bytes_sent 与 bytes_received 统计连接流上读写的 HTTP/2 线上字节：帧头、帧负载以及 24 字节客户端连接前言。
     * TLS 记录开销不计入，因为 TLS 解密位于此连接之下。
     */
    struct http2_statistics {
        std::uint64_t active_connections{0};
        std::uint64_t active_streams{0};
        std::uint64_t completed_streams{0};
        std::uint64_t failed_streams{0};
        std::uint64_t bytes_sent{0};
        std::uint64_t bytes_received{0};
    };
}
#endif
