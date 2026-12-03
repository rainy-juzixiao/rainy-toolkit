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
#ifndef RAINY_NETWORKING_HTTP_MESSAGE_HPP
#define RAINY_NETWORKING_HTTP_MESSAGE_HPP
#include <rainy/core/collections/vector.hpp>
#include <rainy/core/text/string.hpp>

namespace rainy::networking::http {
    enum class http_version {
        http_1_0,
        http_1_1,
        http_2
    };

    struct header_field {
        core::text::string name;
        core::text::string value;
    };

    using header_fields = core::collections::vector<header_field>;

}
#endif
