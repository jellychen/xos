/**
 * @file backend.mm
 * @brief Registers Core Motion on Apple systems without UIKit proximity.
 */

#include "../platform.h"
#include "motion.h"

namespace XOS::Sensors::Detail {

/**
 * @brief Queries Core Motion for sensors present on the device.
 * @return Discovered motion and environmental sensors.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    return DiscoverAppleMotion();
}

/**
 * @brief Opens the selected Core Motion sensor.
 * @param info Device endpoint obtained from discovery.
 * @param options Requested session configuration.
 * @return Active reader or a native setup error.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    return OpenAppleMotion(info, options);
}

}  // namespace XOS::Sensors::Detail
