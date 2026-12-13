/**
 * @file pp-pool-list.h
 * @brief Stores a standard list using pool-backed nodes.
 */

#ifndef TSCC_PP_POOL_LIST_H
#define TSCC_PP_POOL_LIST_H

#include "pp-common.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores a standard list using pool-backed nodes.
 * @tparam T Stored element type.
 */
template <class T>
class TList : public std::list<T, PoolAllocator<T>> {};

}  // namespace XOS::TSCC::PP

#endif
