/**
 * @file motion.h
 * @brief Declares Core Motion endpoints shared by mobile Apple targets.
 */

#ifndef XOS_SENSORS_BACKEND_APPLE_MOTION_H
#define XOS_SENSORS_BACKEND_APPLE_MOTION_H

#include "../platform.h"

namespace XOS::Sensors::Detail {

/**
 * @brief Discovers usable Core Motion channels on the current mobile Apple device.
 * @return Available motion and barometric endpoints.
 */
[[nodiscard]] Result<std::vector<SensorInfo>> DiscoverAppleMotion();

/**
 * @brief Opens a mobile Apple Core Motion stream.
 * @param info Motion endpoint from the Apple catalog.
 * @param options Requested session settings.
 * @return Reader or an availability, permission or setup failure.
 */
[[nodiscard]] Result<std::unique_ptr<Reader>> OpenAppleMotion(
    const SensorInfo& info,
    const Options&    options);

}  // namespace XOS::Sensors::Detail

#endif
