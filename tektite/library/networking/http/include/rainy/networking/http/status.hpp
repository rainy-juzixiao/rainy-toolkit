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
#ifndef RAINY_NETWORKING_HTTP_STATUS_HPP
#define RAINY_NETWORKING_HTTP_STATUS_HPP
#include <rainy/core/text/string_view.hpp>

namespace rainy::networking::http {
    /**
     * \lang english
     * @brief Enumerates HTTP status codes.
     *
     * @brief The enumerators are grouped by their response class: 1xx informational,
     * 2xx success, 3xx redirect, 4xx client error, and 5xx server error.
     *
     * \lang simp-chinese
     * @brief 枚举 HTTP 状态码。
     *
     * @brief 枚举值按其响应类别分组：1xx 信息响应、2xx 成功、3xx 重定向、
     * 4xx 客户端错误以及 5xx 服务端错误。
     */
    enum class http_code {
        // group 100 Response
        continue_ = 100,
        switching_protocols = 101,
        processing = 102,
        early_hints = 103,

        // group 200 Success
        ok = 200,
        created = 201,
        accepted = 202,
        non_authoritative_information = 203,
        no_content = 204,
        reset_content = 205,
        partial_content = 206,
        multi_status = 207,
        already_reported = 208,
        im_used = 226,

        // group 300 redirect
        multiple_choice = 300,
        moved_permanently = 301,
        found = 302,
        see_other = 303,
        not_modified = 304,
        use_proxy = 305,
        // dep
        unused = 306,

        temporary_redirect = 307,
        permanent_redirect = 308,

        // group 400 client-error
        bad_request = 400,
        unauthorized = 401,
        payment_required = 402,
        forbidden = 403,
        not_found = 404,
        method_not_allowed = 405,
        not_acceptable = 406,
        proxy_authentication_required = 407,
        request_timeout = 408,
        conflict = 409,
        gone = 410,
        length_required = 411,
        precondition = 412,
        payload_too_large = 413,
        url_too_long = 414,
        unsupported_media_type = 415,
        range_not_satisfiable = 416,
        expectation_failed = 417,
        im_a_teapot = 418,
        misdirected_request = 421,
        unprocessable_entity = 422,
        locked = 423,
        failed_dependency = 424,
        too_early = 425,
        upgrade_required = 426,
        precondition_required = 428,
        too_many_requests = 429,
        request_header_fields_too_large = 431,
        unavailable_for_legal_reasons = 451,

        // group 500 server error
        internal_server_error = 500,
        not_implemented = 501,
        bad_gateway = 502,
        service_unavailable = 503,
        gateway_timeout = 504,
        http_version_not_supported = 505,
        variant_also_negotiated = 506,
        insufficient_storage = 507,
        loop_detected = 508,
        not_extended = 510,
        network_authentication_required = 511
    };

    /**
     * \lang english
     * @brief Returns the reason phrase for an HTTP status code.
     *
     * @brief Maps the given status code to its standard reason phrase, or returns an
     * empty view when the code is not recognized.
     *
     * \lang simp-chinese
     * @brief 返回 HTTP 状态码对应的原因短语。
     *
     * @brief 将给定状态码映射为标准原因短语，无法识别时返回空视图。
     */
    RAINY_NODISCARD constexpr core::text::string_view http_code_to_msg(http_code code) noexcept {
        switch (code) {
            case http_code::continue_:
                return "Continue";
            case http_code::switching_protocols:
                return "Switching Protocols";
            case http_code::processing:
                return "Processing";
            case http_code::early_hints:
                return "Early Hints";
            case http_code::ok:
                return "OK";
            case http_code::created:
                return "Created";
            case http_code::accepted:
                return "Accepted";
            case http_code::non_authoritative_information:
                return "Non-Authoritative Information";
            case http_code::no_content:
                return "No Content";
            case http_code::reset_content:
                return "Reset Content";
            case http_code::partial_content:
                return "Partial Content";
            case http_code::multi_status:
                return "Multi-Status";
            case http_code::already_reported:
                return "Already Reported";
            case http_code::im_used:
                return "IM Used";
            case http_code::multiple_choice:
                return "Multiple Choices";
            case http_code::moved_permanently:
                return "Moved Permanently";
            case http_code::found:
                return "Found";
            case http_code::see_other:
                return "See Other";
            case http_code::not_modified:
                return "Not Modified";
            case http_code::use_proxy:
                return "Use Proxy";
            case http_code::unused:
                return "Unused";
            case http_code::temporary_redirect:
                return "Temporary Redirect";
            case http_code::permanent_redirect:
                return "Permanent Redirect";
            case http_code::bad_request:
                return "Bad Request";
            case http_code::unauthorized:
                return "Unauthorized";
            case http_code::payment_required:
                return "Payment Required";
            case http_code::forbidden:
                return "Forbidden";
            case http_code::not_found:
                return "Not Found";
            case http_code::method_not_allowed:
                return "Method Not Allowed";
            case http_code::not_acceptable:
                return "Not Acceptable";
            case http_code::proxy_authentication_required:
                return "Proxy Authentication Required";
            case http_code::request_timeout:
                return "Request Timeout";
            case http_code::conflict:
                return "Conflict";
            case http_code::gone:
                return "Gone";
            case http_code::length_required:
                return "Length Required";
            case http_code::precondition:
                return "Precondition Failed";
            case http_code::payload_too_large:
                return "Payload Too Large";
            case http_code::url_too_long:
                return "URI Too Long";
            case http_code::unsupported_media_type:
                return "Unsupported Media Type";
            case http_code::range_not_satisfiable:
                return "Range Not Satisfiable";
            case http_code::expectation_failed:
                return "Expectation Failed";
            case http_code::im_a_teapot:
                return "I'm a teapot";
            case http_code::misdirected_request:
                return "Misdirected Request";
            case http_code::unprocessable_entity:
                return "Unprocessable Entity";
            case http_code::locked:
                return "Locked";
            case http_code::failed_dependency:
                return "Failed Dependency";
            case http_code::too_early:
                return "Too Early";
            case http_code::upgrade_required:
                return "Upgrade Required";
            case http_code::precondition_required:
                return "Precondition Required";
            case http_code::too_many_requests:
                return "Too Many Requests";
            case http_code::request_header_fields_too_large:
                return "Request Header Fields Too Large";
            case http_code::unavailable_for_legal_reasons:
                return "Unavailable For Legal Reasons";
            case http_code::internal_server_error:
                return "Internal Server Error";
            case http_code::not_implemented:
                return "Not Implemented";
            case http_code::bad_gateway:
                return "Bad Gateway";
            case http_code::service_unavailable:
                return "Service Unavailable";
            case http_code::gateway_timeout:
                return "Gateway Timeout";
            case http_code::http_version_not_supported:
                return "HTTP Version Not Supported";
            case http_code::variant_also_negotiated:
                return "Variant Also Negotiates";
            case http_code::insufficient_storage:
                return "Insufficient Storage";
            case http_code::loop_detected:
                return "Loop Detected";
            case http_code::not_extended:
                return "Not Extended";
            case http_code::network_authentication_required:
                return "Network Authentication Required";
        }
        return {};
    }
}

#endif
