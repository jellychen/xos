/**
 * @file fixed-array.h
 * @brief Provides the Abseil fixed-length array.
 */

#ifndef COMMON_CONTAINER_FIXED_ARRAY_H
#define COMMON_CONTAINER_FIXED_ARRAY_H

#include <absl/container/fixed_array.h>

namespace XOS::Common {

/**
 * @brief Provides contiguous storage whose length is fixed at construction.
 */
using absl::FixedArray;

}  // namespace XOS::Common

#endif  // COMMON_CONTAINER_FIXED_ARRAY_H
