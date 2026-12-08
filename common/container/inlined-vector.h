/**
 * @file inlined-vector.h
 * @brief Provides the Abseil inline-capacity vector.
 */

#ifndef COMMON_CONTAINER_INLINED_VECTOR_H
#define COMMON_CONTAINER_INLINED_VECTOR_H

#include <absl/container/inlined_vector.h>

#include <cstddef>
#include <memory>

namespace XOS::Common {

/**
 * @brief Stores a small sequence inline and allocates more storage as needed.
 */
using absl::InlinedVector;

/**
 * @brief Alternate name for Abseil's inline-capacity vector.
 * @tparam T Element type.
 * @tparam N Number of elements stored inline before allocation.
 * @tparam Allocator Allocator used for external storage.
 */
template <typename T, std::size_t N, typename Allocator = std::allocator<T>>
using SmallVector = absl::InlinedVector<T, N, Allocator>;

}  // namespace XOS::Common

#endif  // COMMON_CONTAINER_INLINED_VECTOR_H
