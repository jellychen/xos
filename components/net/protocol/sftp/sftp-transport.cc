/**
 * @file sftp-transport.cc
 * @brief Applies SFTP host-key verification and private-key options.
 */

#include "sftp-transport.h"

#include <stdexcept>

namespace Net::Detail {

/**
 * @brief Applies SFTP host-key verification and private-key options.
 * @param handle Configured libcurl easy handle to update.
 * @param options Transfer protection and authentication settings.
 */
void ConfigureSftp(CURL* handle, const TransferOptions& options) {
    if (options.known_hosts_.empty()) {
        throw std::invalid_argument("SFTP requires an OpenSSH known-hosts file");
    }

    // libcurl checks known hosts during a new SSH handshake. Keep different credentials
    // and trust settings isolated when operations share the reactor's connection cache.
    SetOption(handle, CURLOPT_FRESH_CONNECT, 1L);
    SetOption(handle, CURLOPT_FORBID_REUSE, 1L);
    SetOption(handle, CURLOPT_SSH_KNOWNHOSTS, options.known_hosts_.string().c_str());
    if (!options.private_key_.empty()) {
        SetOption(handle, CURLOPT_SSH_PRIVATE_KEYFILE, options.private_key_.string().c_str());
        SetOption(handle, CURLOPT_KEYPASSWD, options.key_passphrase_.c_str());
    }
}

}  // namespace Net::Detail
