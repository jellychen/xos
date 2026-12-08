/**
 * @file validation.h
 * @brief Validates sensor requests before discovery or asynchronous scheduling.
 */

#ifndef XOS_SENSORS_VALIDATION_H
#define XOS_SENSORS_VALIDATION_H

#include "kind.h"
#include "options.h"

#include <chrono>
#include <cmath>

namespace XOS::Sensors::Detail {

/**
 * @brief Checks the maximum supported time budget for a reading.
 * @param timeout Requested wait between zero and 24 hours.
 * @return True if the wait can be represented without overflowing the scheduler.
 */
[[nodiscard]] inline bool IsValidTimeout(std::chrono::milliseconds timeout) noexcept {
    return timeout.count() >= 0 && timeout <= std::chrono::hours(24);
}

/**
 * @brief Checks portable configuration fields independently of device capabilities.
 * @param kind Requested sensor kind, including custom types opened by Sensor.
 * @param options Requested configuration.
 * @return True if the arguments can be passed to discovery and capability checks.
 */
[[nodiscard]] inline bool IsValidConfiguration(Kind kind, const Options& options) noexcept {
    return kind >= Kind::ACCELEROMETER && kind <= Kind::CUSTOM && std::isfinite(options.rate_hz_) &&
           options.rate_hz_ >= 0.0 && options.rate_hz_ <= 1000000.0 && options.buffer_size_ >= 1 &&
           options.buffer_size_ <= 4096 && options.axes_ >= Axes::DEVICE &&
           options.axes_ <= Axes::USER && options.acceleration_ >= AccelerationMode::COMBINED &&
           options.acceleration_ <= AccelerationMode::USER &&
           options.orientation_degrees_ % 90 == 0;
}

}  // namespace XOS::Sensors::Detail

#endif
