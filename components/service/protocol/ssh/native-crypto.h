/**
 * @file native-crypto.h
 * @brief Selects the system crypto provider for the common SSH transport.
 */

#ifndef XOS_SERVICE_PROTOCOL_SSH_NATIVE_CRYPTO_H
#define XOS_SERVICE_PROTOCOL_SSH_NATIVE_CRYPTO_H

#include "context.h"

#if defined(_WIN32) && !defined(__CYGWIN__)
#include "../../backend/windows/ssh-crypto.h"
#else
#include "../../backend/macos/ssh-crypto.h"
#endif

namespace XOS::Service::Detail {

/**
 * @brief Create a session using a listener-owned native host key.
 * @param key Borrowed native P-256 host key.
 * @param auth Borrowed authentication callback.
 * @param command Borrowed exec callback, or empty.
 * @param files Borrowed SFTP snapshot, or null.
 * @return Owned SSH protocol session.
 */
std::unique_ptr<SshSession> StartSshSession(
    SshHostKey                         key,
    const EventLoop::SshAuthenticator& auth,
    const EventLoop::SshCommand&       command,
    const EventLoop::SftpFiles*        files);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SSH_NATIVE_CRYPTO_H
