/**
 * @file str_split.h
 * @brief Provides the upstream Abseil str split API.
 */

#ifndef COMMON_STRINGS_STR_SPLIT_H
#define COMMON_STRINGS_STR_SPLIT_H

#include <absl/strings/str_split.h>

namespace XOS::Common {

/**
 * @brief Splits borrowed text using a delimiter.
 */
using absl::StrSplit;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_STR_SPLIT_H
