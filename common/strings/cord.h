/**
 * @file cord.h
 * @brief Provides the upstream Abseil cord API.
 */

#ifndef COMMON_STRINGS_CORD_H
#define COMMON_STRINGS_CORD_H

#include <absl/strings/cord.h>

namespace XOS::Common {

/**
 * @brief Owns a byte sequence that can share its storage between values.
 */
using absl::Cord;

/**
 * @brief Retains an external buffer and runs its releaser at the end of use.
 */
using absl::MakeCordFromExternal;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_CORD_H
