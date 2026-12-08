/**
 * @file backend.mm
 * @brief Registers watchOS motion and barometric sensor facilities.
 */

#include "../platform.h"
#include "../apple/motion.h"

namespace XOS::Sensors::Detail {

/**
 * @brief Queries Core Motion for sensors present on the watch.
 * @return Discovered watchOS sensors.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    return DiscoverAppleMotion();
}

/**
 * @brief Opens the selected watchOS Core Motion sensor.
 * @param info Watch endpoint obtained from discovery.
 * @param options Requested session configuration.
 * @return Active reader or a native setup error.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    return OpenAppleMotion(info, options);
}

}  // namespace XOS::Sensors::Detail
