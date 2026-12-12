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
#ifndef RAINY_NETWORKING_HTTP_IMPLEMENTS_PROXY_ENV_HPP
#define RAINY_NETWORKING_HTTP_IMPLEMENTS_PROXY_ENV_HPP

#include <rainy/core/container/optional.hpp>
#include <rainy/networking/http/implements/proxy.hpp>

namespace rainy::networking::http::implements {
    class proxy_routes {
    public:
        explicit proxy_routes(const core::container::optional<proxy_options> &options);

        const proxy_target *select(core::text::string_view scheme, core::text::string_view host, std::uint16_t port) const noexcept;

    private:
        core::container::optional<proxy_target> explicit_;
        core::container::optional<proxy_target> http_;
        core::container::optional<proxy_target> https_;
        core::collections::vector<core::text::string> bypass_;
    };
}
#endif
