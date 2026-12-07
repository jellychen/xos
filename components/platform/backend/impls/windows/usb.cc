/**
 * @file usb.cc
 * @brief Enumerates present Windows USB device nodes through SetupAPI.
 */

#include "../../peripheral-native.h"
#include "../../../../../common/functional/scope-exit.h"
#include "status-error.h"

#include <windows.h>
#include <setupapi.h>

#include <array>
#include <functional>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Decodes a four-digit ID from a Windows USB instance name.
 * @param instance Borrowed instance name reported by SetupAPI.
 * @param prefix Component immediately before the hexadecimal descriptor.
 * @return The USB descriptor, when present and valid.
 */
std::optional<std::uint16_t> UsbId(std::wstring_view instance, std::wstring_view prefix) {
    const auto start = instance.find(prefix);
    if (start == std::wstring_view::npos || start + prefix.size() + 4 > instance.size()) {
        return std::nullopt;
    }
    unsigned value = 0;
    for (const auto digit : instance.substr(start + prefix.size(), 4)) {
        const auto hexadecimal = std::wstring_view(L"0123456789ABCDEF").find(digit);
        if (hexadecimal == std::wstring_view::npos) {
            return std::nullopt;
        }
        value = value * 16 + static_cast<unsigned>(hexadecimal);
    }
    return static_cast<std::uint16_t>(value);
}

}  // namespace

/**
 * @brief Reads USB device nodes without returning the serials embedded in PnP instance paths.
 * @return The visible device inventory or a SetupAPI failure.
 */
Result<UsbStatus> ReadNativeUsbStatus() {
    const auto set =
        SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) {
        return WindowsStatusError(GetLastError());
    }
    const XOS::Common::ScopeExit release([&]() noexcept { SetupDiDestroyDeviceInfoList(set); });
    UsbStatus               snapshot;
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA info{};
        info.cbSize = sizeof(info);
        if (!SetupDiEnumDeviceInfo(set, index, &info)) {
            const auto error = GetLastError();
            if (error != ERROR_NO_MORE_ITEMS) {
                return WindowsStatusError(error);
            }
            return snapshot;
        }
        std::array<wchar_t, 512> name{};
        if (!SetupDiGetDeviceInstanceIdW(
                set, &info, name.data(), static_cast<DWORD>(name.size()), nullptr)) {
            const auto error = GetLastError();
            if (error == ERROR_NO_SUCH_DEVINST) {
                continue;
            }
            return WindowsStatusError(error);
        }
        std::wstring_view device(name.data());
        const auto        vendor  = UsbId(device, L"VID_");
        const auto        product = UsbId(device, L"PID_");
        if (vendor && product && device.find(L"&MI_") == std::wstring_view::npos) {
            snapshot.devices_.push_back(
                {std::to_string(std::hash<std::wstring_view>{}(device)), vendor, product});
        }
    }
}

}  // namespace XOS::Platform::Internal
