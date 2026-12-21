/**
 * @file system-support.h
 * @brief Declares the build's native Bluetooth capability query.
 */

#ifndef XOS_IO_BLUETOOTH_SYSTEM_SUPPORT_H
#define XOS_IO_BLUETOOTH_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Bluetooth {

/**
 * @brief Reports the native backend included in this build without accessing hardware.
 * @return Support level for the default client on the current target.
 * @see Client::GetStatus() for adapter presence, state and access at runtime.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_SYSTEM_SUPPORT_H
