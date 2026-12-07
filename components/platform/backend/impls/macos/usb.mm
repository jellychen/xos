/**
 * @file usb.mm
 * @brief Enumerates USB devices and observes IOKit topology notifications.
 */

#include "../../backend-internal.h"
#include "../../peripheral-native.h"

#import <CoreFoundation/CFNumber.h>
#import <IOKit/IOKitLib.h>
#import <dispatch/dispatch.h>

namespace XOS::Platform::Internal {
namespace {

constexpr char kUsbClass[] = "IOUSBHostDevice";

/**
 * @brief Reads an optional USB descriptor number without copying unrelated device properties.
 * @param device Borrowed registry entry.
 * @param key USB descriptor property to read.
 * @return Value in the range of a USB ID, or an empty value.
 */
std::optional<std::uint16_t> UsbId(io_service_t device, CFStringRef key) {
    const auto value = IORegistryEntryCreateCFProperty(device, key, kCFAllocatorDefault, 0);
    if (!value) {
        return std::nullopt;
    }
    std::int32_t number = 0;
    const bool   valid =
        CFGetTypeID(value) == CFNumberGetTypeID() &&
        CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberSInt32Type, &number);
    CFRelease(value);
    return valid && number >= 0 && number <= UINT16_MAX
               ? std::optional<std::uint16_t>(static_cast<std::uint16_t>(number))
               : std::nullopt;
}

/**
 * @brief Drains an iterator so the next IOKit notification can arrive.
 * @param iterator Native iterator whose objects are transferred to this function.
 */
void Drain(io_iterator_t iterator) {
    while (const auto device = IOIteratorNext(iterator)) {
        IOObjectRelease(device);
    }
}

/**
 * @brief Keeps native device notification state alive until its serial queue drains.
 */
struct DeviceObservation {
    SignalStatus          signal_;
    dispatch_queue_t      queue_ = dispatch_queue_create("nxr.platform.usb", DISPATCH_QUEUE_SERIAL);
    IONotificationPortRef port_  = IONotificationPortCreate(MACH_PORT_NULL);
    io_iterator_t         attached_ = IO_OBJECT_NULL;
    io_iterator_t         detached_ = IO_OBJECT_NULL;

    /**
     * @brief Stops native notification delivery before releasing the callback context.
     */
    ~DeviceObservation() {
        if (port_) {
            IONotificationPortDestroy(port_);
            dispatch_sync(
                queue_,
                ^{
                });
        }
        if (attached_) {
            IOObjectRelease(attached_);
        }
        if (detached_) {
            IOObjectRelease(detached_);
        }
    }
};

/**
 * @brief Rearms the native registration and wakes the portable inventory worker.
 * @param context Live device observation used by the dispatch queue.
 * @param iterator Iterator of devices reported by IOKit.
 */
void DeviceChanged(void* context, io_iterator_t iterator) {
    Drain(iterator);
    try {
        static_cast<DeviceObservation*>(context)->signal_(StatusSignal::REFRESH);
    } catch (...) {
        // Native callbacks cannot unwind into IOKit.
    }
}

}  // namespace

/**
 * @brief Enumerates macOS USB host devices without opening them.
 * @return Registry identities and optional vendor and product descriptors.
 */
Result<UsbStatus> ReadNativeUsbStatus() {
    io_iterator_t iterator = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(MACH_PORT_NULL, IOServiceMatching(kUsbClass), &iterator) !=
        KERN_SUCCESS) {
        return Unavailable("macOS could not enumerate USB devices");
    }
    UsbStatus result;
    while (const auto device = IOIteratorNext(iterator)) {
        std::uint64_t id = 0;
        if (IORegistryEntryGetRegistryEntryID(device, &id) == KERN_SUCCESS) {
            const auto vendor  = UsbId(device, CFSTR("idVendor"));
            const auto product = UsbId(device, CFSTR("idProduct"));
            IOObjectRelease(device);
            try {
                result.devices_.push_back({std::to_string(id), vendor, product});
            } catch (...) {
                IOObjectRelease(iterator);
                throw;
            }
        } else {
            IOObjectRelease(device);
        }
    }
    IOObjectRelease(iterator);
    return result;
}

/**
 * @brief Watches arrival and termination for one IOKit service class.
 * @param serviceClass IOKit class name used in the matching dictionaries.
 * @param signal Callback that requests a fresh inventory.
 * @return Native storage token or an empty registration on failure.
 */
static NativeObservation ObserveMacDeviceClass(const char* serviceClass, SignalStatus signal) {
    auto watch = std::make_shared<DeviceObservation>();
    if (!watch->port_) {
        return {};
    }
    watch->signal_ = std::move(signal);
    if (IOServiceAddMatchingNotification(
            watch->port_,
            kIOFirstMatchNotification,
            IOServiceMatching(serviceClass),
            DeviceChanged,
            watch.get(),
            &watch->attached_) != KERN_SUCCESS ||
        IOServiceAddMatchingNotification(
            watch->port_,
            kIOTerminatedNotification,
            IOServiceMatching(serviceClass),
            DeviceChanged,
            watch.get(),
            &watch->detached_) != KERN_SUCCESS) {
        return {};
    }
    // Arm both iterators before the queue starts handling changes.
    Drain(watch->attached_);
    Drain(watch->detached_);
    IONotificationPortSetDispatchQueue(watch->port_, watch->queue_);
    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
}

/**
 * @brief Refreshes the inventory when a macOS USB host device changes.
 * @param signal Worker notification callback.
 * @return Owning IOKit registration.
 */
NativeObservation ObserveNativeUsb(SignalStatus signal) {
    return ObserveMacDeviceClass(kUsbClass, std::move(signal));
}

/**
 * @brief Refreshes the inventory when a macOS HID service changes.
 * @param signal Worker notification callback.
 * @return Owning IOKit registration.
 */
NativeObservation ObserveAppleInputDevices(SignalStatus signal) {
    return ObserveMacDeviceClass("IOHIDDevice", std::move(signal));
}

}  // namespace XOS::Platform::Internal
