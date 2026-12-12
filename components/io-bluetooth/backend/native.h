/**
 * @file native.h
 * @brief Declares the factory supplied by the selected platform backend.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_NATIVE_H
#define XOS_IO_BLUETOOTH_BACKEND_NATIVE_H

#include "../backend.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Constructs the system-native transport for a new session.
 * @return An owned Bluetooth backend, or null if none is available.
 */
[[nodiscard]] std::unique_ptr<Backend> CreateNativeBackend();

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_NATIVE_H
