/**
 * @file backend.cc
 * @brief Implements deadline and fix checks shared by platform backends.
 */

#include "backend.h"

#include <algorithm>

namespace XOS::Location::Detail {

/**
 * @brief Compute how much time remains before the deadline.
 * @param deadline End of the total request budget.
 * @return Nonnegative duration in milliseconds.
 */
std::chrono::milliseconds Remaining(Deadline deadline) noexcept {
    return std::max(
        std::chrono::milliseconds::zero(),
        std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()));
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
    return IsValidPosition(position) && position.timestamp_ >= earliestFix;
}

/**
 * @brief Allow for providers reporting elapsed time at millisecond resolution.
 * @param options Request preferences.
 * @return Earliest permissible timestamp rounded down to a millisecond.
 */
std::chrono::system_clock::time_point EarliestFix(const RequestOptions& options) noexcept {
    return std::chrono::floor<std::chrono::milliseconds>(std::chrono::system_clock::now()) -
           options.maximum_age_;
}

}  // namespace XOS::Location::Detail
