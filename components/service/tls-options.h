/**
 * @file tls-options.h
 * @brief Configures certificate and key files for HTTPS and secure WebSocket servers.
 */

#ifndef XOS_SERVICE_TLS_OPTIONS_H
#define XOS_SERVICE_TLS_OPTIONS_H

#include <filesystem>

namespace XOS::Service {

/**
 * @brief Points to the PEM certificate chain and its matching private key.
 */
struct TlsOptions {
    std::filesystem::path certificate_;  ///< PEM chain, with the server certificate first.
    std::filesystem::path private_key_;  ///< Matching unencrypted PEM private key.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_TLS_OPTIONS_H
