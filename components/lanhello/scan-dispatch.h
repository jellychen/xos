/**
 * @file scan-dispatch.h
 * @brief Bridges the portable scan API to the native readiness reactor.
 */

#ifndef XOS_LANHELLO_SCAN_DISPATCH_H
#define XOS_LANHELLO_SCAN_DISPATCH_H

#include "api-config.h"
#include "cancellation.h"
#include "scan-result.h"

#include <chrono>
#include <optional>
#include <string_view>

namespace XOS::LanHello::Detail {

/**
 * @brief Deliver a completion without letting application exceptions escape into the I/O loop.
 * @param callback Completion to invoke.
 * @param result Owned result passed to the callback.
 */
void DeliverScan(const ScanCallback& callback, ScanResult&& result) noexcept;

/**
 * @brief Check whether a scan can complete without acquiring any native resources.
 * @param timeout Requested scan duration.
 * @return Immediate outcome (including zero for success), or no value if I/O is needed.
 */
[[nodiscard]] std::optional<std::error_code> ImmediateScanStatus(
    std::chrono::milliseconds timeout) noexcept;

/**
 * @brief Submit the scan or report an immediate result through the completion.
 * @param timeout Scan duration measured from this call.
 * @param excludeId Local service identifier copied if submitted.
 * @param cancel Shared stop request.
 * @param completion Completion moved on enqueue. Empty callbacks are ignored.
 * @param userCallback True to deliver accepted native requests off the I/O thread.
 */
void SubmitScan(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation&       cancel,
    ScanCallback              completion,
    bool                      userCallback);

#if defined(XOS_LANHELLO_LEGACY_API)
/**
 * @brief Unwrap a scan for the original exception-based interface.
 * @param result Owned portable result.
 * @return Collected devices.
 * @throws std::invalid_argument If the scan arguments were invalid.
 * @throws std::system_error If the scan failed.
 */
[[nodiscard]] std::vector<Device> UnwrapScan(ScanResult&& result);
#endif

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_SCAN_DISPATCH_H
