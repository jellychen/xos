/**
 * @file str_join.h
 * @brief Provides the upstream Abseil str join API.
 */

#ifndef COMMON_STRINGS_STR_JOIN_H
#define COMMON_STRINGS_STR_JOIN_H

#include <absl/strings/str_join.h>

namespace XOS::Common {

/**
 * @brief Joins formatted elements with a separator.
 */
using absl::StrJoin;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_STR_JOIN_H
