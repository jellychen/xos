/**
 * @file backend.cc
 * @brief Implements deadline and fix checks shared by platform backends.
 */

#include "backend.h"

namespace XOS::Location::Detail {

/**
 * @brief Compute how much time remains before the deadline.
 * @param deadline End of the total request budget.
 * @return Nonnegative duration in milliseconds.
 */
std::chrono::milliseconds Remaining(Deadline deadline) noexcept {
    const auto now = std::chrono::steady_clock::now();
    if (deadline <= now) {
        return {};
    }
    return std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
}

/**
 * @brief Accept small provider clock differences without letting a future fix dominate the cache.
 * @param timestamp UTC timestamp supplied by the provider.
 * @return True when the timestamp is no more than one second in the future.
 */
bool IsPlausibleTimestamp(std::chrono::system_clock::time_point timestamp) noexcept {
    return timestamp <= std::chrono::system_clock::now() + std::chrono::seconds(1);
}

/**
 * @brief Check mandatory fields and minimum timestamp.
 * @param position Fix to inspect.
 * @param earliestFix Earliest permissible timestamp.
 * @return True for a usable fix.
 */
bool IsUsable(
    const Position&                       position,
    std::chrono::system_clock::time_point earliestFix) noexcept {
    return IsValidPosition(position) && position.timestamp_ >= earliestFix &&
           IsPlausibleTimestamp(position.timestamp_);
}

/**
 * @brief Apply the age limit to the request's submission time rather than backend startup.
 * @param options Request preferences.
 * @param deadline Submission time plus the requested timeout.
 * @return Earliest permissible timestamp rounded down to a millisecond.
 */
std::chrono::system_clock::time_point EarliestFix(
    const RequestOptions& options,
    Deadline              deadline) noexcept {
    // Convert the elapsed dispatch and setup time between clock domains, not their epochs.
    const auto elapsed = std::chrono::steady_clock::now() - (deadline - options.timeout_);
    return std::chrono::floor<std::chrono::milliseconds>(
               std::chrono::system_clock::now() - elapsed) -
           options.maximum_age_;
}

}  // namespace XOS::Location::Detail
