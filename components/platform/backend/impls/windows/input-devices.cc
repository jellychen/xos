/**
 * @file input-devices.cc
 * @brief Reads the Windows Raw Input inventory without registering global input hooks.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "status-error.h"
#include "observation.h"

#include <windows.h>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Maps a Windows Raw Input entry to its HID role.
 * @param entry Device list item from the current Windows session.
 * @return Recognized role or an empty value for devices outside the supported roles.
 */
std::optional<InputDeviceKind> Classify(const RAWINPUTDEVICELIST& entry) {
    if (entry.dwType == RIM_TYPEKEYBOARD) {
        return InputDeviceKind::KEYBOARD;
    }
    if (entry.dwType == RIM_TYPEMOUSE) {
        return InputDeviceKind::MOUSE;
    }
    if (entry.dwType != RIM_TYPEHID) {
        return std::nullopt;
    }
    RID_DEVICE_INFO device{.cbSize = sizeof(RID_DEVICE_INFO)};
    UINT            size = sizeof(device);
    if (GetRawInputDeviceInfoW(entry.hDevice, RIDI_DEVICEINFO, &device, &size) == UINT(-1)) {
        return std::nullopt;
    }
    if (device.hid.usUsagePage == 0x0d && device.hid.usUsage == 0x05) {
        return InputDeviceKind::TOUCHPAD;
    }
    if (device.hid.usUsagePage == 0x01 &&
        (device.hid.usUsage == 0x04 || device.hid.usUsage == 0x05)) {
        return InputDeviceKind::GAMEPAD;
    }
    return std::nullopt;
}

/**
 * @brief Copies the Raw Input interface path that identifies an attached device.
 * @param handle Borrowed handle from the current Windows session.
 * @return Opaque device identity or an empty string when the device has departed.
 */
std::string DeviceId(HANDLE handle) {
    UINT count = 0;
    if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, nullptr, &count) == UINT(-1) || !count) {
        return {};
    }
    std::wstring name(count, L'\0');
    if (GetRawInputDeviceInfoW(handle, RIDI_DEVICENAME, name.data(), &count) == UINT(-1)) {
        return {};
    }
    return WindowsStatusUtf8(name.c_str());
}

}  // namespace

/**
 * @brief Reads attached Raw Input devices, retrying if the inventory grows during enumeration.
 * @return Recognized devices and roles or a native enumeration error.
 */
Result<InputDevicesStatus> ReadNativeInputDevices() {
    InputDevicesStatus snapshot{
        .supported_kinds_ = {
                             InputDeviceKind::KEYBOARD,
                             InputDeviceKind::MOUSE,
                             InputDeviceKind::TOUCHPAD,
                             InputDeviceKind::GAMEPAD}
    };
    for (int attempt = 0; attempt < 3; ++attempt) {
        UINT count = 0;
        if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) == UINT(-1)) {
            return WindowsStatusError(GetLastError());
        }
        if (!count) {
            return snapshot;
        }
        std::vector<RAWINPUTDEVICELIST> devices(count);
        const auto                      result =
            GetRawInputDeviceList(devices.data(), &count, sizeof(RAWINPUTDEVICELIST));
        if (result == UINT(-1)) {
            const auto failure = GetLastError();
            if (failure == ERROR_INSUFFICIENT_BUFFER) {
                continue;
            }
            return WindowsStatusError(failure);
        }
        for (UINT index = 0; index < result; ++index) {
            const auto& entry = devices[index];
            if (const auto kind = Classify(entry)) {
                auto id = DeviceId(entry.hDevice);
                if (!id.empty()) {
                    snapshot.devices_.push_back({std::move(id), {}, *kind});
                }
            }
        }
        return snapshot;
    }
    return Unavailable("The Windows input device inventory changed during enumeration");
}

}  // namespace XOS::Platform::Internal
