/**
 * @file source_location.h
 * @brief Provides the upstream Abseil source location API.
 */

#ifndef COMMON_TYPES_SOURCE_LOCATION_H
#define COMMON_TYPES_SOURCE_LOCATION_H

#include <absl/types/source_location.h>

namespace XOS::Common {

/**
 * @brief Provides the upstream type for capturing a source location.
 */
using CurrentSourceLocation = absl::SourceLocation;

}  // namespace XOS::Common

#endif  // COMMON_TYPES_SOURCE_LOCATION_H
