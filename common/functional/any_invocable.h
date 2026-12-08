/**
 * @file any_invocable.h
 * @brief Provides the upstream Abseil any invocable API.
 */

#ifndef COMMON_FUNCTIONAL_ANY_INVOCABLE_H
#define COMMON_FUNCTIONAL_ANY_INVOCABLE_H

#include <absl/functional/any_invocable.h>

namespace XOS::Common {

/**
 * @brief Owns a move-only callable with the selected invocation signature.
 */
using absl::AnyInvocable;

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_ANY_INVOCABLE_H
