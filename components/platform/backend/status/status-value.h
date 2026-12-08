/**
 * @file status-value.h
 * @brief Combines the observable system status snapshots.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_STATUS_VALUE_H
#define NXR_PLATFORM_BACKEND_STATUS_STATUS_VALUE_H

#include "trash-status.h"
#include "power-status.h"
#include "clock-status.h"
#include "bluetooth-status.h"
#include "audio-status.h"
#include "wifi-status.h"
#include "display-status.h"
#include "calendar-status.h"
#include "pointer-position.h"
#include "clipboard-status.h"
#include "usb-status.h"
#include "audio-devices-status.h"
#include "camera-status.h"
#include "input-devices-status.h"
#include "network-interfaces-status.h"
#include "input-method-status.h"

#include <variant>

namespace XOS::Platform {

/**
 * @brief Typed value delivered by a system status reader.
 */
using StatusValue = std::variant<
    TrashStatus,
    PowerStatus,
    ClockStatus,
    BluetoothStatus,
    AudioStatus,
    WifiStatus,
    DisplayStatus,
    CalendarStatus,
    PointerPosition,
    ClipboardStatus,
    UsbStatus,
    AudioDevicesStatus,
    CameraStatus,
    InputDevicesStatus,
    NetworkInterfacesStatus,
    InputMethodStatus>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_STATUS_VALUE_H
