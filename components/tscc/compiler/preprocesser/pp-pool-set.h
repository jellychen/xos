/**
 * @file pp-pool-set.h
 * @brief Stores ordered keys using pool-backed nodes.
 */

#ifndef TSCC_PP_POOL_SET_H
#define TSCC_PP_POOL_SET_H

#include "pp-common.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores ordered keys using pool-backed nodes.
 * @tparam K Key type.
 * @tparam CMP Strict weak ordering predicate for keys.
 */
template <class K, class CMP = std::less<K>>
class TSet : public std::set<K, CMP, PoolAllocator<K>> {};

}  // namespace XOS::TSCC::PP

#endif
