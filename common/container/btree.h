/**
 * @file btree.h
 * @brief Exposes Abseil ordered B-tree maps and sets.
 */

#ifndef COMMON_CONTAINER_BTREE_H
#define COMMON_CONTAINER_BTREE_H

#include <absl/container/btree_map.h>
#include <absl/container/btree_set.h>

#include <functional>
#include <memory>
#include <utility>

namespace XOS::Common {

/**
 * @brief Stores distinct ordered key-value pairs in a B-tree.
 */
template <
    typename Key,
    typename Value,
    typename Compare   = std::less<Key>,
    typename Allocator = std::allocator<std::pair<const Key, Value>>>
using BTreeMap = absl::btree_map<Key, Value, Compare, Allocator>;

/**
 * @brief Stores ordered key-value pairs with repeated keys in a B-tree.
 */
template <
    typename Key,
    typename Value,
    typename Compare   = std::less<Key>,
    typename Allocator = std::allocator<std::pair<const Key, Value>>>
using BTreeMultiMap = absl::btree_multimap<Key, Value, Compare, Allocator>;

/**
 * @brief Stores distinct ordered keys in a B-tree.
 */
template <typename Key, typename Compare = std::less<Key>, typename Allocator = std::allocator<Key>>
using BTreeSet = absl::btree_set<Key, Compare, Allocator>;

/**
 * @brief Stores repeated ordered keys in a B-tree.
 */
template <typename Key, typename Compare = std::less<Key>, typename Allocator = std::allocator<Key>>
using BTreeMultiSet = absl::btree_multiset<Key, Compare, Allocator>;

}  // namespace XOS::Common

#endif  // COMMON_CONTAINER_BTREE_H
