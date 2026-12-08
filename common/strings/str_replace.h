/**
 * @file str_replace.h
 * @brief Provides the upstream Abseil str replace API.
 */

#ifndef COMMON_STRINGS_STR_REPLACE_H
#define COMMON_STRINGS_STR_REPLACE_H

#include <absl/strings/str_replace.h>

namespace XOS::Common {

/**
 * @brief Replaces matching string fragments.
 */
using absl::StrReplaceAll;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_STR_REPLACE_H
