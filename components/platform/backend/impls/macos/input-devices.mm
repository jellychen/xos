/**
 * @file input-devices.mm
 * @brief Enumerates HID devices exposed by macOS without opening their input streams.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "../../../../../common/functional/scope-exit.h"

#import <Foundation/Foundation.h>
#include <IOKit/hid/IOHIDManager.h>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Maps one HID service to every supported role it declares.
 * @param device Device supplied by the HID manager.
 * @param snapshot Destination input inventory.
 */
void AddDevice(IOHIDDeviceRef device, InputDevicesStatus& snapshot) {
    const auto    service    = IOHIDDeviceGetService(device);
    std::uint64_t registryId = 0;
    if (!service || IORegistryEntryGetRegistryEntryID(service, &registryId) != KERN_SUCCESS) {
        return;
    }
    const auto  property = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    const auto* name     = property && CFGetTypeID(property) == CFStringGetTypeID()
                               ? [(__bridge NSString*)property UTF8String]
                               : nullptr;
    const auto  add      = [&](InputDeviceKind kind) {
        snapshot.devices_.push_back({std::to_string(registryId), name ? name : "", kind});
    };
    if (IOHIDDeviceConformsTo(device, 0x01, 0x06)) {
        add(InputDeviceKind::KEYBOARD);
    }
    if (IOHIDDeviceConformsTo(device, 0x0d, 0x05)) {
        add(InputDeviceKind::TOUCHPAD);
    } else if (IOHIDDeviceConformsTo(device, 0x01, 0x02)) {
        add(InputDeviceKind::MOUSE);
    }
    if (IOHIDDeviceConformsTo(device, 0x01, 0x04) || IOHIDDeviceConformsTo(device, 0x01, 0x05)) {
        add(InputDeviceKind::GAMEPAD);
    }
}

}  // namespace

/**
 * @brief Collects attached devices and HID roles visible to the current macOS application.
 * @return The HID inventory or a service error.
 */
Result<InputDevicesStatus> ReadNativeInputDevices() {
    @autoreleasepool {
        const auto manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
        if (!manager) {
            return Unavailable("Could not create a macOS HID device manager");
        }
        IOHIDManagerSetDeviceMatching(manager, nullptr);
        const auto devices = IOHIDManagerCopyDevices(manager);
        CFRelease(manager);
        InputDevicesStatus snapshot{
            .supported_kinds_ = {
                                 InputDeviceKind::KEYBOARD,
                                 InputDeviceKind::MOUSE,
                                 InputDeviceKind::TOUCHPAD,
                                 InputDeviceKind::GAMEPAD}
        };
        if (devices) {
            const XOS::Common::ScopeExit release([devices]() noexcept { CFRelease(devices); });
            std::vector<const void*>     values(static_cast<std::size_t>(CFSetGetCount(devices)));
            if (!values.empty()) {
                CFSetGetValues(devices, values.data());
            }
            for (const auto value : values) {
                AddDevice(static_cast<IOHIDDeviceRef>(const_cast<void*>(value)), snapshot);
            }
        }
        return snapshot;
    }
}

}  // namespace XOS::Platform::Internal
