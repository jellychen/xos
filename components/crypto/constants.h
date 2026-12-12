/**
 * @file constants.h
 * @brief Numeric crypto constants and the compatibility default TLS cipher list.
 */

#ifndef XOS_CRYPTO_CONSTANTS_H
#define XOS_CRYPTO_CONSTANTS_H

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND

#include <cstdint>
#include <optional>
#include <string_view>

namespace XOS::Crypto {

/**
 * @brief Looks up a numeric entry from Node.js crypto.constants by its standard name.
 * @param name Exact constant name.
 * @return Value, or an empty result for unknown names and text constants.
 */
[[nodiscard]] std::optional<std::int64_t> GetCryptoConstant(std::string_view name) noexcept;

/**
 * @brief Returns the Node.js 26 reference default TLS cipher list.
 * @return Static cipher list string, independent of process command line options.
 */
[[nodiscard]] std::string_view DefaultCipherList() noexcept;

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_HAS_BACKEND

#endif
