/**
 * @file substitute.h
 * @brief Provides the upstream Abseil substitute API.
 */

#ifndef COMMON_STRINGS_SUBSTITUTE_H
#define COMMON_STRINGS_SUBSTITUTE_H

#include <absl/strings/substitute.h>

namespace XOS::Common {

/**
 * @brief Builds an owned string by inserting positional arguments.
 */
using absl::Substitute;

/**
 * @brief Appends text with positional substitution to an existing string.
 */
using absl::SubstituteAndAppend;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_SUBSTITUTE_H
