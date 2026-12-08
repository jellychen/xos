/**
 * @file scan-dispatch.cc
 * @brief Handles completion and error delivery consistently across platform backends.
 */

#include "api-config.h"
#include "scan-dispatch.h"

#include <utility>

#if defined(XOS_LANHELLO_LEGACY_API)
#include <stdexcept>
#endif

#if defined(XOS_LANHELLO_NATIVE)
#include "scan-reactor.h"
#endif

namespace XOS::LanHello::Detail {

/**
 * @brief Invoke an already accepted completion at most once.
 * @param callback Borrowed completion function.
 * @param result Result transferred to the completion.
 */
void DeliverScan(const ScanCallback& callback, ScanResult&& result) noexcept {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        callback(std::move(result));
    } catch (...) {
        // Application exceptions cannot interrupt delivery to other scans.
    }
#else
    callback(std::move(result));
#endif
}

/**
 * @brief Validate the support and timeout rules shared by callbacks and tasks.
 * @param timeout Requested scan duration.
 * @return Immediate success or error, or no value for a positive native scan.
 */
std::optional<std::error_code> ImmediateScanStatus(std::chrono::milliseconds timeout) noexcept {
    if (!IsSupported()) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    if (timeout < std::chrono::milliseconds::zero()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (timeout == std::chrono::milliseconds::zero()) {
        return std::error_code{};
    }
    return std::nullopt;
}

/**
 * @brief Report immediate outcomes or enqueue work on the shared asynchronous I/O loop.
 * @param timeout Maximum listening window.
 * @param excludeId Local advertisement to omit.
 * @param cancel Shared cancellation handle.
 * @param completion Completion function, or empty to skip submission.
 * @param userCallback True for an application callback instead of an internal promise.
 */
void SubmitScan(
    std::chrono::milliseconds         timeout,
    [[maybe_unused]] std::string_view excludeId,
    const Cancellation&               cancel,
    ScanCallback                      completion,
    [[maybe_unused]] bool             userCallback) {
    if (!completion) {
        return;
    }
    if (const auto immediate = ImmediateScanStatus(timeout)) {
        DeliverScan(completion, {{}, *immediate, !*immediate && cancel.IsCanceled()});
    } else if (cancel.IsCanceled()) {
        DeliverScan(completion, {{}, {}, true});
#if defined(XOS_LANHELLO_NATIVE)
    } else {
        SubmitNativeScan(timeout, excludeId, cancel, completion, userCallback);
#endif
    }
}

#if defined(XOS_LANHELLO_LEGACY_API)
/**
 * @brief Convert a portable result to the original throwing API.
 * @param result Owned scan result.
 * @return Devices, including partial results on cancellation.
 * @throws std::invalid_argument If the timeout was invalid.
 * @throws std::system_error If a transport or runtime operation failed.
 */
std::vector<Device> UnwrapScan(ScanResult&& result) {
    if (result.error_ == std::errc::invalid_argument) {
        throw std::invalid_argument("LanHello: invalid scan arguments");
    }
    if (result.error_) {
        throw std::system_error(result.error_, "LanHello: discovery");
    }
    return std::move(result.devices_);
}
#endif

}  // namespace XOS::LanHello::Detail
