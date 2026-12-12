/**
 * @file pp-pool-list.h
 * @brief Stores a standard list using pool-backed nodes.
 */

#ifndef GLSL_PP_POOL_LIST_H
#define GLSL_PP_POOL_LIST_H

#include "pp-common.h"

namespace GLSL {

/**
 * @brief Stores a standard list using pool-backed nodes.
 * @tparam T Stored element type.
 */
template <class T>
class TList : public std::list<T, PoolAllocator<T>> {};

}  // namespace GLSL

#endif
