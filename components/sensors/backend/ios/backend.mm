/**
 * @file backend.mm
 * @brief Registers iOS Core Motion and UIKit sensor facilities.
 */

#include "../platform.h"
#include "../apple/motion.h"
#include "proximity.h"

namespace XOS::Sensors::Detail {

/**
 * @brief Discovers available iOS motion sensors and the UIKit proximity candidate.
 * @return Native catalog, or an Apple Motion discovery error.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    auto sensors = DiscoverAppleMotion();
    if (sensors) {
        DiscoverProximity(sensors.GetValue());
    }
    return sensors;
}

/**
 * @brief Opens the requested iOS sensor through its owning framework.
 * @param info Descriptor returned by the iOS catalog.
 * @param options Settings for this sensor.
 * @return An active stream or its native failure.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    if (info.kind_ == Kind::PROXIMITY && info.id_ == "ios:proximity") {
        return OpenProximity(options);
    }
    return OpenAppleMotion(info, options);
}

}  // namespace XOS::Sensors::Detail
