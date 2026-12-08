/**
 * @file bluetooth-binding.h
 * @brief Exposes the HarmonyOS Bluetooth host callbacks for an app-owned Node-API module.
 */

#ifndef NXR_PLATFORM_BACKEND_HARMONYOS_BLUETOOTH_BINDING_H
#define NXR_PLATFORM_BACKEND_HARMONYOS_BLUETOOTH_BINDING_H

#include <napi/native_api.h>

namespace XOS::Platform {

/**
 * @brief Binds the host with a power handler and an initial status value.
 * @param env Live Node-API environment that owns this host.
 * @param info Power handler or null for observation only, and the current status code.
 * An undefined first argument detaches the host.
 * @return JavaScript boolean indicating whether the request was applied.
 */
napi_value BindHarmonyBluetooth(napi_env env, napi_callback_info info);

/**
 * @brief Publishes one status change from the environment that owns the host.
 * @param env Live Node-API environment.
 * @param info Bluetooth access state or a negated error code from the ArkTS host.
 * @return JavaScript boolean indicating whether the update was accepted.
 */
napi_value ReportHarmonyBluetoothState(napi_env env, napi_callback_info info);

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_HARMONYOS_BLUETOOTH_BINDING_H
