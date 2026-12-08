/**
 * @file system-support.h
 * @brief Exposes the system-level support query for sensors.
 */

#ifndef XOS_SENSORS_SYSTEM_SUPPORT_H
#define XOS_SENSORS_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::Sensors {

/**
 * @brief Reports the capabilities included in this build without opening any device.
 * @return The integration level, independent of local hardware and permissions.
 * @see ListSensors
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Sensors

#endif
