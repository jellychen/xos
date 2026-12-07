/**
 * @file pem-key.h
 * @brief Loads the PEM EC private-key format shared by Apple and Windows SSH.
 */

#ifndef XOS_SERVICE_PROTOCOL_SSH_PEM_KEY_H
#define XOS_SERVICE_PROTOCOL_SSH_PEM_KEY_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Check whether the identity path selects an unencrypted SEC1 PEM key.
 * @param identity SSH listener credentials.
 * @return True for a .pem or .key file, unless a Windows store identity was selected.
 */
bool IsPemHostKey(const TlsOptions& identity);

/**
 * @brief Read an unencrypted SEC1 P-256 key as X9.63 public point followed by private scalar.
 * @param identity Request containing the PEM file path.
 * @param error Receives the I/O or format error.
 * @return Sensitive owned bytes, which the caller clears after importing the key.
 */
std::vector<unsigned char> ReadPemHostKey(const TlsOptions& identity, std::error_code& error);

/**
 * @brief Explicitly clear temporaries containing private key material.
 * @param data Writable memory.
 * @param size Number of bytes to clear.
 */
void ClearHostKey(void* data, std::size_t size) noexcept;

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SSH_PEM_KEY_H
