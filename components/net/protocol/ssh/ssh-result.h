/**
 * @file ssh-result.h
 * @brief Output and process status from an SSH exec channel.
 */

#ifndef NXR_NET_PROTOCOL_SSH_SSH_RESULT_H
#define NXR_NET_PROTOCOL_SSH_SSH_RESULT_H

#include <string>

namespace Net {

/**
 * @brief Owns the remote command's standard output, standard error and exit status.
 */
struct SshResult {
    /**
     * @brief Exact output bytes from the two SSH streams.
     */
    std::string stdout_, stderr_;

    /**
     * @brief Exit status reported by the remote SSH server.
     */
    int exit_status_ = 0;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SSH_SSH_RESULT_H
