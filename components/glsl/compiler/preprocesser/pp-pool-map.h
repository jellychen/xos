/**
 * @file pp-pool-map.h
 * @brief Stores ordered key-value pairs using pool-backed nodes.
 */

#ifndef GLSL_PP_POOL_MAP_H
#define GLSL_PP_POOL_MAP_H

#include "pp-common.h"

namespace GLSL {

/**
 * @brief Stores ordered key-value pairs using pool-backed nodes.
 * @tparam K Key type.
 * @tparam D Mapped value type.
 * @tparam CMP Strict weak ordering predicate for keys.
 */
template <class K, class D, class CMP = std::less<K>>
class TMap : public std::map<K, D, CMP, PoolAllocator<std::pair<K const, D>>> {};

}  // namespace GLSL

#endif
