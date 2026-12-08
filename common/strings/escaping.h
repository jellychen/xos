/**
 * @file escaping.h
 * @brief Provides the upstream Abseil escaping API.
 */

#ifndef COMMON_STRINGS_ESCAPING_H
#define COMMON_STRINGS_ESCAPING_H

#include <absl/strings/escaping.h>

namespace XOS::Common {

/**
 * @brief Escapes a byte sequence using C escape syntax.
 */
using absl::CEscape;

/**
 * @brief Decodes C escape syntax into an output string.
 */
using absl::CUnescape;

/**
 * @brief Encodes bytes using padded standard Base64.
 */
using absl::Base64Escape;

/**
 * @brief Decodes input with the upstream standard Base64 acceptance rules.
 */
using absl::Base64Unescape;

/**
 * @brief Encodes bytes using unpadded URL-safe Base64.
 */
using absl::WebSafeBase64Escape;

/**
 * @brief Decodes input with the upstream URL-safe Base64 acceptance rules.
 */
using absl::WebSafeBase64Unescape;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_ESCAPING_H
