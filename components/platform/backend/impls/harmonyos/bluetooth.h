/**
 * @file bluetooth.h
 * @brief Connects HarmonyOS Bluetooth status and control to the portable backend.
 */

#ifndef NXR_PLATFORM_BACKEND_HARMONYOS_BLUETOOTH_H
#define NXR_PLATFORM_BACKEND_HARMONYOS_BLUETOOTH_H

#include "../../status-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Reads the native Bluetooth switch or its last state from the application host.
 * @return The current adapter state or a platform error.
 */
Result<BluetoothStatus> ReadHarmonyBluetooth();

/**
 * @brief Checks whether the runtime or an application host exposes Bluetooth snapshots.
 * @return True when a reader may produce Bluetooth state.
 */
bool HasHarmonyBluetoothReader();

/**
 * @brief Checks whether the host currently accepts Bluetooth switch requests.
 * @return Control availability, including a missing host or system feature.
 */
Availability HarmonyBluetoothControl();

/**
 * @brief Routes a switch request to the active application ability.
 * @param enabled Requested switch state.
 * @return Success if queued for the host, or a platform error.
 */
ActionResult SetHarmonyBluetooth(bool enabled);

/**
 * @brief Identifies the observation coverage of the current Bluetooth host.
 * @return Native notifications with sampling when an ArkTS host is bound, or sampling alone.
 */
ObservationSource HarmonyBluetoothSource();

/**
 * @brief Listens to Bluetooth changes published by the application host.
 * @param signal Callback used to wake the subscription worker.
 * @return Owning relay token with its observation source.
 */
NativeObservation ObserveHarmonyBluetooth(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_HARMONYOS_BLUETOOTH_H
