/**
 * @file function_ref.h
 * @brief Provides the upstream Abseil function ref API.
 */

#ifndef COMMON_FUNCTIONAL_FUNCTION_REF_H
#define COMMON_FUNCTIONAL_FUNCTION_REF_H

#include <absl/functional/function_ref.h>

namespace XOS::Common {

/**
 * @brief Borrows a callable using the selected invocation signature.
 */
using absl::FunctionRef;

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_FUNCTION_REF_H
