/**
 * @file pp-pool-unordered-map.h
 * @brief Stores hashed key-value pairs using pool-backed nodes.
 */

#ifndef GLSL_PP_POOL_UNORDERED_MAP_H
#define GLSL_PP_POOL_UNORDERED_MAP_H

#include "pp-common.h"
#include "pp-string-hash.h"

namespace GLSL {

/**
 * @brief Stores hashed key-value pairs using pool-backed nodes.
 * @tparam K Key type.
 * @tparam D Mapped value type.
 * @tparam HASH Hash function for keys.
 * @tparam PRED Equality predicate for keys.
 */
template <class K, class D, class HASH = std::hash<K>, class PRED = std::equal_to<K>>
class TUnorderedMap
    : public std::unordered_map<K, D, HASH, PRED, PoolAllocator<std::pair<K const, D>>> {};

}  // namespace GLSL

#endif
