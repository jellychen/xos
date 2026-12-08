/**
 * @file proximity.h
 * @brief Describes the UIKit proximity endpoint used on iPhone.
 */

#ifndef XOS_SENSORS_BACKEND_IOS_PROXIMITY_H
#define XOS_SENSORS_BACKEND_IOS_PROXIMITY_H

#include "../platform.h"

namespace XOS::Sensors::Detail {

/**
 * @brief Adds an iPhone proximity candidate without enabling the hardware.
 * @param sensors Native catalog to extend.
 */
void DiscoverProximity(std::vector<SensorInfo>& sensors);

/**
 * @brief Enables UIKit proximity monitoring.
 * @param options Requested software sampling settings.
 * @return An owned reader or an availability, thread or setup error.
 */
[[nodiscard]] Result<std::unique_ptr<Reader>> OpenProximity(const Options& options);

}  // namespace XOS::Sensors::Detail

#endif
