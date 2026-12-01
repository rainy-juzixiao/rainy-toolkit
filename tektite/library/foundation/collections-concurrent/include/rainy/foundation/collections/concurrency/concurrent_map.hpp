#ifndef RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP
#define RAINY_FOUNDATION_COLLECTIONS_CONCURRENCY_CONCURRENT_MAP_HPP

#include <rainy/foundation/collections/concurrency/concurrent_unordered_map.hpp>

namespace rainy::foundation::collections::concurrency {
    template <typename Key, typename Mapped, typename Hash = utility::hash<Key>>
    using concurrent_map = concurrent_unordered_map<Key, Mapped, Hash>;
}

namespace rainy::collections::concurrency {
    using foundation::collections::concurrency::concurrent_map;
}

#endif
