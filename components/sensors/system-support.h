/**
 * @file system-support.h
 * @brief Exposes the system-level support query for sensors.
 */

#ifndef XOS_SENSORS_SYSTEM_SUPPORT_H
#define XOS_SENSORS_SYSTEM_SUPPORT_H

#include "../../common/types/system-support.h"

namespace XOS::Sensors {

/**
 * @brief Checks backend and runtime availability without opening any device.
 * @return The integration level, or UNSUPPORTED when no system provider can run.
 * @details Use HasSensor for hardware discovery and CheckSensor for actual access.
 * @see ListSensors
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Sensors

#endif
