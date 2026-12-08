/**
 * @file str_cat.h
 * @brief Provides the upstream Abseil str cat API.
 */

#ifndef COMMON_STRINGS_STR_CAT_H
#define COMMON_STRINGS_STR_CAT_H

#include <absl/strings/str_cat.h>

namespace XOS::Common {

/**
 * @brief Concatenates textual representations into an owned string.
 */
using absl::StrCat;

/**
 * @brief Appends textual representations to an existing string.
 */
using absl::StrAppend;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_STR_CAT_H
