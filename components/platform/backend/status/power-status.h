/**
 * @file power-status.h
 * @brief Reports independent battery, charge, and external power states.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_POWER_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_POWER_STATUS_H

#include "status-kind.h"

#include <chrono>
#include <optional>

namespace XOS::Platform {

/**
 * @brief Reports independent battery, charge, and external power states.
 */
struct PowerStatus {
    /**
     * @brief Whether a system battery is present, if known.
     */
    std::optional<bool> battery_present_;
    /**
     * @brief Battery capacity as a percentage from 0 to 100.
     */
    std::optional<int> battery_percent_;
    /**
     * @brief Whether external power is online, if known.
     */
    std::optional<bool> external_power_;
    /**
     * @brief Type of the active power source.
     */
    PowerSource source_ = PowerSource::UNKNOWN;
    /**
     * @brief Charging state of the observed battery.
     */
    ChargeState charging_ = ChargeState::UNKNOWN;
    /**
     * @brief Whether the operating system is limiting battery use.
     */
    std::optional<bool> battery_saver_;
    /**
     * @brief Estimated remaining battery time, if available.
     */
    std::optional<std::chrono::seconds> remaining_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const PowerStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_POWER_STATUS_H
