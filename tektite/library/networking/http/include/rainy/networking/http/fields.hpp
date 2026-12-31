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
#ifndef RAINY_NETWORKING_HTTP_FIELDS_HPP
#define RAINY_NETWORKING_HTTP_FIELDS_HPP
#include <cstddef>
#include <rainy/core/container/optional.hpp>
#include <rainy/networking/http/body.hpp>
#include <rainy/networking/http/message.hpp>
#include <system_error>

namespace rainy::networking::http {
    class request;
    class result;

    using parameter_values = core::collections::vector<core::text::string>;
    struct form_part {
        core::text::string name;
        core::container::optional<core::text::string> filename;
        core::text::string content_type;
        core::text::string data;
    };
    using form_parts = core::collections::vector<form_part>;
    RAINY_TOOLKIT_API rain_fn url_encode(core::text::string_view input, bool form = false) -> core::text::string;
    RAINY_TOOLKIT_API rain_fn url_decode(core::text::string_view input, std::error_code &error, bool form = false)
        -> core::text::string;
    RAINY_TOOLKIT_API rain_fn parse_query(core::text::string_view query, std::error_code &error, bool form = false) -> header_fields;
    RAINY_TOOLKIT_API rain_fn encode_form(const header_fields &fields) -> core::text::string;
    RAINY_TOOLKIT_API rain_fn encode_multipart(const form_parts &parts, core::text::string_view boundary) -> core::text::string;
    RAINY_TOOLKIT_API rain_fn parse_multipart(core::text::string_view body, core::text::string_view content_type,
                                              std::error_code &error, std::size_t max_parts = 1024) -> form_parts;

    /**
     * \lang english
     * @brief Bounds the work performed by read_multipart.
     *
     * @brief Each value is an inclusive limit and zero is a real limit, not "unlimited". max_parts counts parts
     * that begin, so max_parts=0 rejects every part (a closing delimiter with no parts is still accepted).
     * max_header_size counts the raw header block of one part up to, but excluding, the terminating CRLF CRLF;
     * zero accepts only an empty header block, which cannot describe a valid part. max_part_size counts the
     * payload bytes delivered for one part, excluding boundary delimiters; zero accepts only empty parts. The
     * total request size is not limited here; the server's max_request_body_size remains authoritative for the
     * bytes delivered through request::read_body.
     *
     * \lang simp-chinese
     * @brief 限制 read_multipart 的工作量。
     *
     * @brief 每个值都是包含式上限，零是真实上限而非“不限”。max_parts 统计开始的 part 数量，
     * 因此 max_parts=0 拒绝任何 part（不含 part 的结束分隔符仍被接受）。max_header_size 统计单个 part
     * 的原始头块，不含结尾的空行 CRLF CRLF；零仅接受空头块（无法描述合法 part）。max_part_size 统计
     * 单个 part 交付的正文负载字节数，不含边界分隔符；零仅接受空 part。
     * 这里不限制请求总字节数；总限额仍由服务端 max_request_body_size 通过 request::read_body 控制。
     */
    struct multipart_limits {
        std::size_t max_parts{1024};
        std::size_t max_header_size{16u * 1024u};
        std::size_t max_part_size{16u * 1024u * 1024u};
    };

    /**
     * \lang english
     * @brief Carries the metadata of one streaming multipart part.
     *
     * @brief name may repeat across parts. filename is metadata only: the reader never joins paths, validates
     * filesystem names or writes files. content_type is empty when the part has no Content-Type header.
     *
     * \lang simp-chinese
     * @brief 保存一个流式 multipart part 的元数据。
     *
     * @brief name 可以在多个 part 间重复。filename 仅作元数据：读取器不会拼接路径、校验文件系统名称或写文件。
     * part 没有 Content-Type 头时 content_type 为空。
     */
    struct multipart_part_info {
        core::text::string name;
        core::container::optional<core::text::string> filename;
        core::text::string content_type;
    };

    /**
     * \lang english
     * @brief Invoked once before the first data chunk of each part.
     *
     * @brief Returning an error aborts the read before any bytes of that part are delivered. The referenced
     * metadata is valid only for the duration of the call; copy any field that must outlive it.
     *
     * \lang simp-chinese
     * @brief 在每个 part 的第一个数据块之前调用一次。
     *
     * @brief 返回错误会在该 part 的任何字节交付前中止读取。所引用的元数据仅在本次调用期间有效；
     * 需要延长生命周期的字段必须自行复制。
     */
    using multipart_begin_handler = functional::move_only_delegate<std::error_code(const multipart_part_info &)>;

    /**
     * \lang english
     * @brief Invoked once after the last data chunk of each part, including empty parts.
     *
     * @brief It is not invoked when framing, a limit, the begin handler or the data sink failed. Returning an
     * error aborts the read.
     *
     * \lang simp-chinese
     * @brief 在每个 part 的最后一个数据块之后调用一次，空 part 也会调用。
     *
     * @brief 帧格式、限额、begin 处理器或数据 sink 失败时不会调用。返回错误会中止读取。
     */
    using multipart_end_handler = functional::move_only_delegate<std::error_code()>;

    /**
     * \lang english
     * @brief Move-only writer input: part metadata plus a single-use body source.
     *
     * @brief An empty source delegate encodes an empty part body.
     *
     * \lang simp-chinese
     * @brief 仅可移动的写入器输入：part 元数据加一个单次消费的正文源。
     *
     * @brief 空的 source 委托编码为空 part 正文。
     */
    struct multipart_part_source {
        multipart_part_info info;
        body_source source;
    };
    using multipart_part_sources = core::collections::vector<multipart_part_source>;

    /**
     * \lang english
     * @brief Reads a multipart/form-data request body incrementally.
     *
     * @brief For every part the begin handler runs first, then the data sink receives arbitrary non-empty
     * chunks, then the end handler runs. The request body is consumed once through request::read_body: a
     * streaming request cannot be read again, while a buffered request body remains available for another
     * call. An empty begin, end or data handler is a no-op (the data sink discards bytes). Nested multipart
     * bodies are delivered as ordinary part bytes and are not parsed. The closing delimiter may be followed by
     * an epilogue, which is ignored.
     *
     * @brief Returns a result holding a response on success or the first error. An invalid content type,
     * framing or header yields invalid_argument; an exceeded multipart limit yields message_size; an error
     * returned by begin, the data sink or end is propagated unchanged; an exception from those handlers or
     * from the body source yields io_error.
     *
     * \lang simp-chinese
     * @brief 增量读取 multipart/form-data 请求正文。
     *
     * @brief 每个 part 先调用 begin 处理器，随后数据 sink 接收任意非空数据块，最后调用 end 处理器。
     * 请求正文通过 request::read_body 单次消费：流式请求不能再次读取，缓冲式请求正文可再次调用。
     * 空的 begin、end 或数据处理器视为无操作（数据 sink 丢弃字节）。嵌套 multipart 正文按普通 part
     * 字节交付，不会被解析。结束分隔符之后的 epilogue 会被忽略。
     *
     * @brief 成功返回含响应的 result，失败返回首个错误。非法 Content-Type、帧或头返回 invalid_argument；
     * 超过 multipart 限额返回 message_size；begin、数据 sink 或 end 返回的错误原样传播；
     * 这些处理器或正文源抛出异常时返回 io_error。
     */
    RAINY_TOOLKIT_API rain_fn read_multipart(const request &incoming, multipart_begin_handler begin, body_sink sink,
                                             multipart_end_handler end, multipart_limits limits = {}) -> result;

    /**
     * \lang english
     * @brief Creates a streaming body_source that writes multipart/form-data.
     *
     * @brief The caller chooses the boundary and the matching Content-Type header; the boundary must satisfy
     * the existing multipart boundary rules. Part data is scanned incrementally with a lookbehind bounded by
     * the delimiter length and is never buffered as a whole. If the delimiter fragment CRLF "--" boundary
     * occurs inside part data, the source fails with invalid_argument instead of emitting an ambiguous body.
     * Invalid boundary or metadata (control characters in name, filename or content_type) also fail with
     * invalid_argument. A zero maximum yields invalid_argument because an empty append would signal the end
     * of the body.
     *
     * \lang simp-chinese
     * @brief 创建一个流式输出 multipart/form-data 的 body_source。
     *
     * @brief 边界及对应的 Content-Type 头由调用者选择，边界须满足现有 multipart 边界规则。part 数据以受
     * 分隔符长度约束的有限 lookbehind 增量扫描，绝不整体缓冲。若 part 数据中出现分隔符片段
     * CRLF "--" boundary，源返回 invalid_argument，而不会输出有歧义的正文。非法边界或元数据
     * （name、filename 或 content_type 含控制字符）同样返回 invalid_argument。maximum 为零时返回
     * invalid_argument，因为追加零字节会被视为正文结束。
     */
    RAINY_TOOLKIT_API rain_fn make_multipart_source(multipart_part_sources parts, core::text::string_view boundary) -> body_source;
}

namespace rainy::networking::http::implements {
    RAINY_TOOLKIT_API rain_fn parse_media_type(core::text::string_view value, core::text::string_view &type,
                                               core::text::string_view &subtype, header_fields &parameters) -> bool;
}
#endif
