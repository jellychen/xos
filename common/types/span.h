/**
 * @file span.h
 * @brief Provides the upstream Abseil span API.
 */

#ifndef COMMON_TYPES_SPAN_H
#define COMMON_TYPES_SPAN_H

#include <absl/types/span.h>

namespace XOS::Common {

/**
 * @brief Borrows a contiguous sequence of elements.
 */
using absl::Span;

/**
 * @brief Builds a mutable span over a borrowed range.
 */
using absl::MakeSpan;

/**
 * @brief Builds a read-only span over a borrowed range.
 */
using absl::MakeConstSpan;

}  // namespace XOS::Common

#endif  // COMMON_TYPES_SPAN_H
