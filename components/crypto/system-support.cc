/**
 * @file system-support.cc
 * @brief Reports the cryptography capabilities available on the current system.
 */

#include "system-support.h"

#include "crypto-features.h"

#if XOS_CRYPTO_HAS_BACKEND
#include <openssl/evp.h>
#include <openssl/provider.h>
#endif

namespace XOS::Crypto {

/**
 * @brief Report the current system and build's cryptography support.
 * @details Recheck provider availability after changes to the process FIPS setting.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if XOS_CRYPTO_HAS_BACKEND
    const char* provider = EVP_default_properties_is_fips_enabled(nullptr) ? "fips" : "default";
    if (OSSL_PROVIDER_available(nullptr, provider) == 1) {
        return SystemSupport::SUPPORTED;
    }
#endif
    return SystemSupport::UNSUPPORTED;
}

}  // namespace XOS::Crypto
