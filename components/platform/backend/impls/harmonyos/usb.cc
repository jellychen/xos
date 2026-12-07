/**
 * @file usb.cc
 * @brief Enumerates HarmonyOS USB host devices through the public USB manager.
 */

#include "observation.h"
#include "../../status-internal.h"
#include "../../../../../common/functional/scope-exit.h"

#if __has_include(<BasicServicesKit/ohusb_manager.h>)
#include <BasicServicesKit/ohusb_manager.h>
#endif

namespace XOS::Platform::Internal {

#if __has_include(<BasicServicesKit/ohusb_manager.h>)
namespace {

/**
 * @brief Holds optional USB host entry points for the lifetime of the process.
 */
struct HarmonyUsbApi {
    void* library_ = dlopen("libohusb_manager.so", RTLD_LOCAL | RTLD_NOW);
    decltype(&OH_UsbManager_GetUsbDeviceList) read_ =
        HarmonySymbol<decltype(read_)>(library_, "OH_UsbManager_GetUsbDeviceList");
    decltype(&OH_UsbManager_FreeUsbDeviceList) free_ =
        HarmonySymbol<decltype(free_)>(library_, "OH_UsbManager_FreeUsbDeviceList");
};

/**
 * @brief Resolves the USB manager once without contacting the system service.
 * @return USB list and matching release functions when present.
 */
const HarmonyUsbApi& UsbApi() {
    static const auto* const api = new HarmonyUsbApi;
    return *api;
}

}  // namespace
#endif

/**
 * @brief Checks that USB enumeration and its cleanup are supported by the OS.
 * @return True when both USB manager entry points are available.
 */
bool HasHarmonyUsbReader() {
#if __has_include(<BasicServicesKit/ohusb_manager.h>)
    return UsbApi().read_ && UsbApi().free_;
#else
    return false;
#endif
}

/**
 * @brief Reads USB host addresses and descriptors without requesting device I/O permissions.
 * @return Visible devices, a USB manager error, or unsupported on older SDKs and runtimes.
 */
Result<UsbStatus> ReadNativeUsbStatus() {
#if __has_include(<BasicServicesKit/ohusb_manager.h>)
    const auto& api = UsbApi();
    if (!HasHarmonyUsbReader()) {
        return Unsupported();
    }
    OH_UsbManager_UsbDevice* devices = nullptr;
    std::uint32_t            count   = 0;
    const auto               status  = api.read_(&devices, &count);
    if (status == OH_USBMANAGER_ERROR_PERMISSION_DENIED) {
        return Error{ErrorCode::PERMISSION_DENIED, "HarmonyOS USB host access is restricted"};
    }
    if (status != OH_USBMANAGER_SUCCESS || (count != 0 && !devices)) {
        return Unavailable("Could not enumerate HarmonyOS USB host devices");
    }
    const XOS::Common::ScopeExit release([&]() noexcept { api.free_(devices, count); });
    UsbStatus               snapshot;
    for (std::uint32_t index = 0; index < count; ++index) {
        const auto& device = devices[index];
        snapshot.devices_.push_back(
            {std::to_string(device.busNum) + "/" + std::to_string(device.devAddress),
             device.vendorId,
             device.productId});
    }
    return snapshot;
#else
    return Unsupported();
#endif
}

}  // namespace XOS::Platform::Internal
