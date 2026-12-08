/**
 * @file identity-bytes.h
 * @brief Selects borrowed credentials or reads a bounded credential file during startup.
 */

#ifndef XOS_SERVICE_IDENTITY_BYTES_H
#define XOS_SERVICE_IDENTITY_BYTES_H

#include "service.h"

namespace XOS::Service::Detail {

/**
 * @brief Obtain a credentials view that remains valid through the native import.
 * @param options In-memory or file-backed credentials.
 * @param limit Maximum supported credential size in bytes.
 * @param storage Owns bytes when the caller selected a file.
 * @param error Receives a setup error.
 * @return Nonempty credential bytes on success.
 */
std::string_view ReadIdentityBytes(
    const TlsOptions& options, std::size_t limit, std::string& storage, std::error_code& error);

/**
 * @brief Explicitly clear a temporary buffer containing private key material.
 * @param data Writable memory.
 * @param size Number of bytes to clear.
 */
void ClearIdentityBytes(void* data, std::size_t size) noexcept;

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_IDENTITY_BYTES_H
