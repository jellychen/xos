/**
 * @file string_view.h
 * @brief Provides the upstream Abseil string view API.
 */

#ifndef COMMON_STRINGS_STRING_VIEW_H
#define COMMON_STRINGS_STRING_VIEW_H

#include <absl/strings/string_view.h>

namespace XOS::Common {

/**
 * @brief Borrows a contiguous character range.
 */
using StringView = absl::string_view;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_STRING_VIEW_H
