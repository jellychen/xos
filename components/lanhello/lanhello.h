/**
 * @file lanhello.h
 * @brief Local TCP service advertisement and bounded peer discovery.
 */

#ifndef XOS_LANHELLO_LANHELLO_H
#define XOS_LANHELLO_LANHELLO_H

#include "system-support.h"
#include "discovery.h"

#if defined(XOS_LANHELLO_LEGACY_API)

#include "cancellation.h"
#include "device.h"

#include <chrono>
#include <future>
#include <memory>
#include <string_view>
#include <system_error>
#include <vector>

namespace XOS::LanHello {

/**
 * @brief Publishes an application TCP service until this object is destroyed.
 */
class Advertiser final {
public:

    /**
     * @brief Start advertising a service on multicast-capable network interfaces.
     * @param name UTF-8 display name, 1 to 63 bytes. Copied during the call.
     * @param port Port of the application's TCP listener. Must be nonzero.
     * @throws std::invalid_argument If the display name or port is invalid.
     * @throws std::system_error If a transport or worker cannot start.
     */
    Advertiser(std::string_view name, std::uint16_t port);

    /**
     * @brief Stop publishing, send a goodbye when possible and join the worker.
     */
    ~Advertiser();

    /**
     * @brief Access this advertisement's generated DNS-SD identifier.
     * @return Identifier borrowed for this object's lifetime. Safe to read across threads.
     */
    [[nodiscard]] std::string_view Id() const noexcept;

    /**
     * @brief Report the current background publication error, if any.
     * @return Zero after successful publication, or an error code describing a failure. The
     *     worker retries network failures. It stops after a nonrecoverable worker failure.
     */
    [[nodiscard]] std::error_code Error() const;

private:

    friend class Discovery;
    struct State;

    /**
     * @brief Start publishing with the selected behavior for startup network errors.
     * @param name UTF-8 display name.
     * @param port Nonzero TCP listener port.
     * @param retryNetwork Whether publication should keep retrying after an initial network error.
     * @throws std::invalid_argument If the name or port is invalid.
     * @throws std::system_error If startup fails and cannot continue in the background.
     */
    Advertiser(std::string_view name, std::uint16_t port, bool retryNetwork);

    /**
     * @brief Owns the publication identity and worker.
     */
    std::unique_ptr<State> state_;
};

/**
 * @brief Browse for devices, blocking for the specified discovery window.
 * @param timeout Scan duration. Zero returns immediately and a negative value is invalid.
 * @param excludeId Optional advertisement identifier to omit, typically Advertiser::Id().
 * @param cancellation Optional cancellation object borrowed until the scan returns.
 * @return Devices found during the scan, ordered by identifier, or an empty vector.
 * @throws std::invalid_argument If the timeout is negative.
 * @throws std::system_error If a transport operation fails.
 */
[[nodiscard]] std::vector<Device> Discover(
    std::chrono::milliseconds timeout      = std::chrono::seconds(2),
    std::string_view          excludeId    = {},
    const Cancellation*       cancellation = nullptr);

/**
 * @brief Run Discover on a worker owned by the returned future.
 * @param timeout Scan duration. Zero returns an empty result and a negative value is invalid.
 * @param excludeId Optional identifier to omit. Copied before the call returns.
 * @param cancellation Optional cancellation object copied before the call returns.
 * @return Future carrying the result or scan error. Dropping the last future can wait for the
 *     worker. Cancel the scan before dropping it if an early return is required.
 * @throws std::system_error If the worker cannot start.
 */
[[nodiscard]] std::future<std::vector<Device>> DiscoverAsync(
    std::chrono::milliseconds timeout      = std::chrono::seconds(2),
    std::string_view          excludeId    = {},
    const Cancellation*       cancellation = nullptr);

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_LEGACY_API

#endif  // XOS_LANHELLO_LANHELLO_H
