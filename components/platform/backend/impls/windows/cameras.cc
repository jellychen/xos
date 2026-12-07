/**
 * @file cameras.cc
 * @brief Enumerates present devices registered as Windows video cameras.
 */

#include "../../peripheral-native.h"
#include "../../../../../common/functional/scope-exit.h"
#include "status-error.h"
#include "observation.h"

#include <windows.h>
#include <setupapi.h>
#include <cfgmgr32.h>

#include <array>

namespace XOS::Platform::Internal {

/**
 * @brief Enumerates SetupAPI camera nodes without activating their drivers for capture.
 * @return Camera identities or a Windows device enumeration error.
 */
Result<CameraStatus> ReadNativeCameras() {
    // KSCATEGORY_VIDEO_CAMERA from the Windows driver kit.
    constexpr GUID cameraClass{
        0xe5323777, 0xf976, 0x4f5b, {0x9b, 0x55, 0xb9, 0x46, 0x99, 0xc4, 0x6e, 0x44}
    };
    const auto set =
        SetupDiGetClassDevsW(&cameraClass, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) {
        return WindowsStatusError(GetLastError());
    }
    const XOS::Common::ScopeExit release([&]() noexcept { SetupDiDestroyDeviceInfoList(set); });
    CameraStatus                 snapshot;
    for (DWORD index = 0;; ++index) {
        SP_DEVINFO_DATA device{.cbSize = sizeof(SP_DEVINFO_DATA)};
        if (!SetupDiEnumDeviceInfo(set, index, &device)) {
            const auto failure = GetLastError();
            if (failure == ERROR_NO_MORE_ITEMS) {
                return snapshot;
            }
            return WindowsStatusError(failure);
        }
        std::array<wchar_t, MAX_DEVICE_ID_LEN> id{};
        if (!SetupDiGetDeviceInstanceIdW(
                set, &device, id.data(), static_cast<DWORD>(id.size()), nullptr)) {
            const auto failure = GetLastError();
            if (failure == ERROR_NO_SUCH_DEVINST) {
                continue;
            }
            return WindowsStatusError(failure);
        }
        snapshot.device_ids_.push_back(WindowsStatusUtf8(id.data()));
    }
}

}  // namespace XOS::Platform::Internal
