/**
 * @file client.h
 * @brief Synchronous and asynchronous SSDP device discovery.
 */

#ifndef NXR_NET_PROTOCOL_SSDP_CLIENT_H
#define NXR_NET_PROTOCOL_SSDP_CLIENT_H

#include "core/stop-token.h"
#include "core/async-callback.h"
#include "device.h"
#include "options.h"

#include <exception>
#include <functional>
#include <future>
#include <vector>

namespace Net {

/**
 * @brief Discovers UPnP devices using a bounded UDP M-SEARCH operation.
 *
 * @details Each call owns its socket. Discovery uses IPv4 by default and can select
 *          an IPv6 multicast interface or a known unicast peer through SsdpOptions.
 */
class SsdpClient final {
public:

    using Devices  = std::vector<SsdpDevice>;
    using Callback = std::function<void(Devices, std::exception_ptr)>;

    /**
     * @brief Search and wait for replies until the time or result limit is reached.
     * @param options Destination, target and limits for this search.
     * @param stop Optional token to cancel discovery.
     * @return Devices in reply order. An empty vector means no matching replies arrived.
     * @throws Error If discovery cannot run or is cancelled.
     * @throws std::invalid_argument If search options are invalid.
     */
    [[nodiscard]] static Devices Discover(SsdpOptions options = {}, StopToken stop = {});

    /**
     * @brief Search using the shared asynchronous I/O reactor.
     * @param options Owned destination, target and limits for this search.
     * @param stop Optional token to cancel discovery.
     * @return Future for the owned results, possibly empty. Cancellation is reported as an error.
     * @throws Error If the reactor cannot accept the search.
     * @throws std::invalid_argument If search options are invalid.
     */
    [[nodiscard]] static std::future<Devices> DiscoverAsync(
        SsdpOptions options = {},
        StopToken   stop    = {});

    /**
     * @brief Deliver the search outcome once on the shared Net callback thread.
     * @param callback Handler receiving owned devices and a failure or an empty exception pointer.
     * @param options Owned destination, target and limits for this search.
     * @param stop Optional token to cancel discovery.
     * @return Future settled after the callback runs, including any exception it throws.
     * @throws Error If the operation or its callback cannot be admitted.
     * @throws std::invalid_argument If the callback is empty or search options are invalid.
     */
    [[nodiscard]] static std::future<void>
    DiscoverAsync(Callback callback, SsdpOptions options = {}, StopToken stop = {});

    /**
     * @brief Dispatch matching advertisements or a discovery error on the Net callback thread.
     * @param callback Owned completion handler.
     * @param options Destination and search limits.
     * @param stop Optional cancellation token.
     * @return Future for callback dispatch.
     */
    static std::future<void> DiscoverWithCallback(
        AsyncCallback<Devices> callback, SsdpOptions options = {}, StopToken stop = {});
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SSDP_CLIENT_H
