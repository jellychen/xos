/**
 * @file context.h
 * @brief Declares identity and callback ownership for SSH listeners.
 */

#ifndef XOS_SERVICE_PROTOCOL_SSH_CONTEXT_H
#define XOS_SERVICE_PROTOCOL_SSH_CONTEXT_H

#include "session.h"

namespace XOS::Service::Detail {

/**
 * @brief Owns an SSH server identity and application channel configuration.
 */
class SshContext {
public:

    /**
     * @brief Release its host identity.
     */
    virtual ~SshContext() = default;

    /**
     * @brief Start a new transport for one accepted connection.
     * @return Session initialized to exchange SSH identification, or null on failure.
     */
    [[nodiscard]] virtual std::unique_ptr<SshSession> Start() const = 0;
};

/**
 * @brief Load an SSH host identity and application handlers.
 * @param identity PKCS#12 bundle containing an ECDSA P-256 private key.
 * @param auth Required authentication callback.
 * @param command Optional command callback.
 * @param files Optional read-only absolute virtual file paths to expose over SFTP.
 * @param error Output setup failure.
 * @return Owned SSH server on supported targets.
 */
std::unique_ptr<SshContext> MakeSsh(
    const TlsOptions&                  identity,
    const EventLoop::SshAuthenticator& auth,
    const EventLoop::SshCommand&       command,
    const EventLoop::SftpFiles*        files,
    std::error_code&                   error);

/**
 * @brief Wire version.
 */
inline constexpr std::string_view kSshIdentification = "SSH-2.0-XOS_Service";

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SSH_CONTEXT_H
