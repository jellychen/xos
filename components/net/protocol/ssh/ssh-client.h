/**
 * @file ssh-client.h
 * @brief Authenticated synchronous and asynchronous SSH exec.
 */

#ifndef NXR_NET_PROTOCOL_SSH_SSH_CLIENT_H
#define NXR_NET_PROTOCOL_SSH_SSH_CLIENT_H

#include "../../core/stop-token.h"
#include "ssh-result.h"
#include "../../core/transfer-options.h"

#include <cstdint>
#include <future>
#include <memory>
#include <string_view>

namespace Net {

/**
 * @brief Runs an explicit command over SSH on a verified, authenticated host.
 */
class SshClient final {
public:

    /**
     * @brief Configure SSH trust, authentication and channel limits.
     * @param options Username, known hosts and password or private key configuration.
     */
    explicit SshClient(TransferOptions options);

    /**
     * @brief Execute a command and collect both output streams within the deadline.
     * @param host SSH hostname or numeric IP address.
     * @param command Command line interpreted by the remote account's shell.
     * @param port SSH server TCP port.
     * @param stop Optional cancellation token.
     * @return Collected output and remote status.
     */
    [[nodiscard]] SshResult Execute(
        std::string_view host,
        std::string_view command,
        std::uint16_t    port = 22,
        Net::StopToken  stop = {}) const;

    /**
     * @brief Execute a command asynchronously.
     * @param host SSH hostname or numeric address copied before return.
     * @param command Command line copied before return.
     * @param port SSH server TCP port.
     * @param stop Optional cancellation token.
     * @return Future for output and remote status.
     */
    [[nodiscard]] std::future<SshResult> ExecuteAsync(
        std::string_view host,
        std::string_view command,
        std::uint16_t    port = 22,
        Net::StopToken  stop = {}) const;

private:

    /**
     * @brief Immutable options retained through background operations.
     */
    std::shared_ptr<const TransferOptions> options_;

    /**
     * @brief Trust and private-key snapshots loaded when constructing the client.
     */
    std::shared_ptr<const std::string> known_hosts_, private_key_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SSH_SSH_CLIENT_H
