/**
 * @file discovery.h
 * @brief One-object API for publishing this device and finding its peers.
 */

#ifndef XOS_LANHELLO_DISCOVERY_H
#define XOS_LANHELLO_DISCOVERY_H

#include "cancellation.h"
#include "scan-task.h"

#include <memory>
#include <system_error>

namespace XOS::LanHello {

/**
 * @brief Publishes an existing TCP service and discovers peers without returning itself.
 */
class Discovery final {
public:

    /**
     * @brief Start publishing the service, retrying automatically if the network is unavailable.
     * @param name Display name in UTF-8, from 1 through 63 bytes. Copied during construction.
     * @param port Port of the application's TCP listener, from 1 through 65535.
     * @throws std::invalid_argument If the name or port is invalid.
     * @throws std::system_error If the identity or worker cannot be created.
     * @details A missing backend or unsupported runtime capability creates an inactive object.
     *     Publication and scanning then report operation_not_supported immediately.
     */
    Discovery(std::string_view name, int port);

    /**
     * @brief Withdraw the publication. Async scans already returned remain independently owned.
     */
    ~Discovery();

    /**
     * @brief Run a blocking scan and return an explicit success or error status.
     * @param timeout Time to listen and retry. Zero returns immediately.
     * @return Devices or an error code such as operation_not_supported when multicast is
     * unavailable.
     */
    [[nodiscard]] ScanResult TryScan(
        std::chrono::milliseconds timeout = std::chrono::seconds(2)) const;

#if defined(XOS_LANHELLO_LEGACY_API)
    /**
     * @brief Find other devices and wait until the scan finishes.
     * @param timeout Time to listen and retry. Zero returns immediately.
     * @return Discovered devices, or an empty vector when no peer responds.
     * @throws std::invalid_argument If the timeout is negative.
     * @throws std::system_error If discovery cannot use the network before the deadline.
     */
    [[nodiscard]] std::vector<Device> Scan(
        std::chrono::milliseconds timeout = std::chrono::seconds(2)) const;
#endif

    /**
     * @brief Start a scan and return its promise-style task.
     * @param timeout Maximum listening window. Nonpositive requests complete immediately.
     * @return Owned task providing IsReady, Cancel and GetResult. Invalid timeouts and platform
     *     errors are available in the result. The task can outlive this Discovery.
     */
    [[nodiscard]] ScanTask ScanAsync(
        std::chrono::milliseconds timeout = std::chrono::seconds(2)) const;

    /**
     * @brief Start a scan and deliver its result once to an application callback.
     * @param callback Completion function. An empty callback skips the scan.
     * @param timeout Maximum listening window, measured from submission.
     * @return Handle for optional cancellation. Ignoring the handle leaves the scan running.
     * @details Native I/O results are delivered serially on a completion thread. Immediate results,
     *     including unsupported, invalid timeout and submission failure, can run before return.
     *     Keep captures alive until delivery and post UI updates to the UI thread.
     */
    Cancellation ScanAsync(
        ScanCallback              callback,
        std::chrono::milliseconds timeout = std::chrono::seconds(2)) const;

    /**
     * @brief Read the local publication identifier.
     * @return Borrowed identifier, or empty if the object is inactive.
     */
    [[nodiscard]] std::string_view Id() const noexcept;

    /**
     * @brief Check whether publishing is currently reporting an error.
     * @return Zero after successful publication, or the most recent publication error.
     */
    [[nodiscard]] std::error_code PublicationError() const;

private:

    struct State;

    /**
     * @brief Publication whose identity is automatically filtered from scan results.
     */
    std::unique_ptr<State> state_;
};

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_DISCOVERY_H
