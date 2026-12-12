/**
 * @file system-support.h
 * @brief Declares the cryptography support query.
 */

#ifndef XOS_CRYPTO_SYSTEM_SUPPORT_H
#define XOS_CRYPTO_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Crypto {

/**
 * @brief Query the cryptography capabilities of the current system and build.
 * @details Checks the compiled backend and the availability of its default or FIPS provider.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Crypto

#endif  // XOS_CRYPTO_SYSTEM_SUPPORT_H
