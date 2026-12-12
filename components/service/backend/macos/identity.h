/**
 * @file identity.h
 * @brief Shares read-only Apple identity import between TLS and SSH.
 */

#ifndef XOS_SERVICE_BACKEND_MACOS_IDENTITY_H
#define XOS_SERVICE_BACKEND_MACOS_IDENTITY_H

#include "../../service.h"

#include <system_error>

#include <CoreFoundation/CoreFoundation.h>

namespace XOS::Service::Detail {

/**
 * @brief Check whether the SDK and system support in-memory PKCS#12 import.
 * @return True if the TLS backend can import server identities.
 */
[[nodiscard]] bool SupportsAppleIdentity() noexcept;

/**
 * @brief Import a PKCS#12 identity without adding it to the user's keychain.
 * @param options Bundle path and password.
 * @param error Output setup error.
 * @return Owned array with its SecIdentity first, or null.
 */
CFArrayRef LoadAppleIdentity(const TlsOptions& options, std::error_code& error);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_MACOS_IDENTITY_H
