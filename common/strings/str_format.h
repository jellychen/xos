/**
 * @file str_format.h
 * @brief Provides the upstream Abseil str format API.
 */

#ifndef COMMON_STRINGS_STR_FORMAT_H
#define COMMON_STRINGS_STR_FORMAT_H

#include <absl/strings/str_format.h>

namespace XOS::Common {

/**
 * @brief Builds an owned string with printf-style formatting.
 */
using absl::StrFormat;

/**
 * @brief Formats arguments for immediate insertion into a stream.
 */
using absl::StreamFormat;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_STR_FORMAT_H
