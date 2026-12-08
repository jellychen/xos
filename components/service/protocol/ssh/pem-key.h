/**
 * @file pem-key.h
 * @brief Loads the PEM EC private-key format shared by Apple and Windows SSH.
 */

#ifndef XOS_SERVICE_PROTOCOL_SSH_PEM_KEY_H
#define XOS_SERVICE_PROTOCOL_SSH_PEM_KEY_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Check whether the identity selects an unencrypted SEC1 PEM key.
 * @param identity SSH listener credentials.
 * @return True for SEC1 PEM bytes or a .pem or .key file.
 */
bool IsPemHostKey(const TlsOptions& identity);

/**
 * @brief Read an unencrypted SEC1 P-256 key as X9.63 public point followed by private scalar.
 * @param identity Request containing PEM bytes or a file path.
 * @param error Receives the I/O or format error.
 * @return Sensitive owned bytes, which the caller clears after importing the key.
 */
std::vector<unsigned char> ReadPemHostKey(const TlsOptions& identity, std::error_code& error);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SSH_PEM_KEY_H
