/**
 * @file scan-reactor.h
 * @brief Native asynchronous scan submission.
 */

#ifndef XOS_LANHELLO_SCAN_REACTOR_H
#define XOS_LANHELLO_SCAN_REACTOR_H

#include "scan-dispatch.h"

#include <memory>

namespace XOS::LanHello::Detail {

class Publication;

/**
 * @brief Register an advertisement with the same I/O loop that services scans.
 * @param publication Shared publication state.
 * @return Startup status after the reactor's first announcement attempt.
 */
[[nodiscard]] std::error_code StartNativePublication(
    const std::shared_ptr<Publication>& publication);

/**
 * @brief Enqueue a positive-timeout scan and wake the shared I/O thread.
 * @param timeout Scan duration.
 * @param excludeId Local advertisement to omit.
 * @param cancel Shared cancellation handle.
 * @param completion Callback moved only when accepted.
 * @param userCallback True to dispatch application code off the I/O thread.
 */
void SubmitNativeScan(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation&       cancel,
    ScanCallback&             completion,
    bool                      userCallback);

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_SCAN_REACTOR_H
