/**
 * @file clock-status.h
 * @brief Snapshot pairing the wall clock and its local time-zone information.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_CLOCK_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_CLOCK_STATUS_H

#include <chrono>
#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Snapshot pairing the wall clock and its local time-zone information.
 */
struct ClockStatus {
    /**
     * @brief Current wall-clock time point.
     */
    std::chrono::system_clock::time_point utc_;
    /**
     * @brief System time-zone identifier, when available.
     */
    std::optional<std::string> time_zone_;
    /**
     * @brief Current offset east of UTC.
     */
    std::optional<std::chrono::seconds> utc_offset_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const ClockStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_CLOCK_STATUS_H
