/**
 * @file harmony-backend.h
 * @brief Declares the HarmonyOS BLE transport factory for the native selector.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_BACKEND_H
#define XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_BACKEND_H

#include "../../backend.h"

namespace XOS::Bluetooth::Detail {

/**
 * @brief Creates a platform host transport with an optional direct NDK status fallback.
 * @param radio Owned status provider for builds running without an ArkTS host.
 * @return A backend that resolves the host lazily when a command is submitted.
 */
[[nodiscard]] std::unique_ptr<Backend> CreateHarmonyHostBackend(std::unique_ptr<Backend>&& radio);

}  // namespace XOS::Bluetooth::Detail

#endif  // XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_BACKEND_H
