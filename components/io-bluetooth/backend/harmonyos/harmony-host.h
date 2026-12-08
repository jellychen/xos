/**
 * @file harmony-host.h
 * @brief Exposes the native bridge used by the HarmonyOS Bluetooth application host.
 */

#ifndef XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_HOST_H
#define XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_HOST_H

#include <napi/native_api.h>

namespace XOS::Bluetooth {

/**
 * @brief Adds Bluetooth host functions to the application's existing native addon.
 * @param env Node-API environment on the ArkTS thread.
 * @param exports Native addon exports to extend during initialization.
 * @return Native addon exports on success, or null on a Node-API failure.
 */
[[nodiscard]] napi_value ExportHarmonyBluetooth(napi_env env, napi_value exports);

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_BACKEND_HARMONYOS_HARMONY_HOST_H
