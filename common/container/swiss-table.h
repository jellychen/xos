/**
 * @file swiss-table.h
 * @brief Exposes the Abseil flat, node and linked hash tables.
 */

#ifndef COMMON_CONTAINER_SWISS_TABLE_H
#define COMMON_CONTAINER_SWISS_TABLE_H

#include <absl/container/flat_hash_map.h>
#include <absl/container/flat_hash_set.h>
#include <absl/container/hash_container_defaults.h>
#include <absl/container/linked_hash_map.h>
#include <absl/container/linked_hash_set.h>
#include <absl/container/node_hash_map.h>
#include <absl/container/node_hash_set.h>

#include <memory>
#include <utility>

namespace XOS::Common {

/**
 * @brief Stores unique keys and values in an open-addressed slot array.
 */
template <
    typename K,
    typename V,
    typename H = absl::DefaultHashContainerHash<K>,
    typename E = absl::DefaultHashContainerEq<K>,
    typename A = std::allocator<std::pair<const K, V>>>
using FlatHashMap = absl::flat_hash_map<K, V, H, E, A>;

/**
 * @brief Stores distinct keys in an open-addressed slot array.
 */
template <
    typename K,
    typename H = absl::DefaultHashContainerHash<K>,
    typename E = absl::DefaultHashContainerEq<K>,
    typename A = std::allocator<K>>
using FlatHashSet = absl::flat_hash_set<K, H, E, A>;

/**
 * @brief Stores entries in nodes to preserve element addresses during rehash.
 */
template <
    typename K,
    typename V,
    typename H = absl::DefaultHashContainerHash<K>,
    typename E = absl::DefaultHashContainerEq<K>,
    typename A = std::allocator<std::pair<const K, V>>>
using NodeHashMap = absl::node_hash_map<K, V, H, E, A>;

/**
 * @brief Stores keys in nodes to preserve element addresses during rehash.
 */
template <
    typename K,
    typename H = absl::DefaultHashContainerHash<K>,
    typename E = absl::DefaultHashContainerEq<K>,
    typename A = std::allocator<K>>
using NodeHashSet = absl::node_hash_set<K, H, E, A>;

/**
 * @brief Provides hash lookup and insertion-ordered iteration for key-value pairs.
 */
template <
    typename K,
    typename V,
    typename H = absl::DefaultHashContainerHash<K>,
    typename E = absl::DefaultHashContainerEq<K>,
    typename A = std::allocator<std::pair<const K, V>>>
using LinkedHashMap = absl::linked_hash_map<K, V, H, E, A>;

/**
 * @brief Provides hash lookup and insertion-ordered iteration for keys.
 */
template <
    typename K,
    typename H = absl::DefaultHashContainerHash<K>,
    typename E = absl::DefaultHashContainerEq<K>,
    typename A = std::allocator<K>>
using LinkedHashSet = absl::linked_hash_set<K, H, E, A>;

}  // namespace XOS::Common

#endif  // COMMON_CONTAINER_SWISS_TABLE_H
