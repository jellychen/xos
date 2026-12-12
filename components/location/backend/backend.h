/**
 * @file backend.h
 * @brief Declares the contract shared by all position backends.
 */

#ifndef XOS_LOCATION_BACKEND_BACKEND_H
#define XOS_LOCATION_BACKEND_BACKEND_H

#include "../location-status.h"
#include "../request-options.h"

namespace XOS::Location::Detail {

/**
 * @brief Monotonic deadline shared by the frontend and provider.
 */
using Deadline = std::chrono::steady_clock::time_point;

/**
 * @brief Check the selected backend before dispatching work or probing the device.
 * @return The backend's capabilities before checking runtime service registration.
 */
[[nodiscard]] SystemSupport GetBackendSupport() noexcept;

#if defined(XOS_LOCATION_HARMONY)
/**
 * @brief Check the optional Location Kit runtime without calling into a location service.
 * @return True if every mandatory entry point is present.
 */
[[nodiscard]] bool HasLocationKit() noexcept;
#endif

/**
 * @brief Acquire one position through the selected system backend.
 * @param options Request preferences.
 * @param deadline Latest acceptable completion time.
 * @param stop Cancellation observer.
 * @return Fix or provider failure.
 */
[[nodiscard]] PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop);

/**
 * @brief Populate available runtime states without prompting or requesting a fix.
 * @param status Output status, initialized with unknown runtime fields.
 */
void QuerySystemStatus(LocationStatus& status);

/**
 * @brief Compute a bounded remaining wait in milliseconds, rounded up.
 * @param deadline End of the total request budget.
 * @return Positive remaining duration, or zero when expired.
 */
[[nodiscard]] std::chrono::milliseconds Remaining(Deadline deadline) noexcept;

/**
 * @brief Check that a fix timestamp could have been produced by the current time.
 * @param timestamp UTC timestamp supplied by the position source.
 * @return True when the fix is no more than one second ahead of the system clock.
 */
[[nodiscard]] bool IsPlausibleTimestamp(std::chrono::system_clock::time_point timestamp) noexcept;

/**
 * @brief Check a fix against a request's permitted age.
 * @param position Fix to inspect.
 * @param earliestFix Earliest permitted wall-clock timestamp.
 * @return True when coordinates and age satisfy the request.
 */
[[nodiscard]] bool IsUsable(
    const Position&                       position,
    std::chrono::system_clock::time_point earliestFix) noexcept;

/**
 * @brief Compute a freshness threshold from the start of a one-shot request.
 * @param options Request preferences.
 * @param deadline Submission time plus the requested timeout.
 * @return Earliest accepted wall-clock timestamp.
 */
[[nodiscard]] std::chrono::system_clock::time_point EarliestFix(
    const RequestOptions& options,
    Deadline              deadline) noexcept;

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_BACKEND_BACKEND_H
