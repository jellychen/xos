/**
 * @file context.cc
 * @brief Manages libusb contexts, device discovery, and event dispatch.
 */

#include "context.h"

#if defined(XOS_USB_HAS_LIBUSB)
#include "backend-error.h"
#include "native.h"
#endif

#include <utility>

namespace XOS::Usb {

/**
 * @brief Adopt a context and record whether discovery is active.
 * @param context Owning libusb context.
 * @param discoverDevices Whether discovery is enabled.
 */
Context::Context(std::shared_ptr<libusb_context>&& context, bool discoverDevices) noexcept
    : context_(std::move(context)), discover_devices_(discoverDevices) {
}

/**
 * @brief Find a device by VID and PID in the current enumeration.
 * @param vendorId Vendor identifier.
 * @param productId Product identifier.
 * @return The first match, an enumeration error, or NOT_FOUND.
 * @throws std::bad_alloc If device enumeration cannot allocate its snapshot.
 */
Result<Device> Context::Find(std::uint16_t vendorId, std::uint16_t productId) const {
    auto devices = ListDevices();
    if (!devices) {
        return Result<Device>::Failure(devices.GetError());
    }
    for (auto& device : devices.GetValue()) {
        const auto& info = device.GetInfo();
        if (info.vendor_id_ == vendorId && info.product_id_ == productId) {
            return Result<Device>::Success(std::move(device));
        }
    }
    return Result<Device>::Failure({ErrorCode::NOT_FOUND, "Find device by VID/PID"});
}

/**
 * @brief Find and open the first visible device with the requested identifiers.
 * @param vendorId Vendor identifier.
 * @param productId Product identifier.
 * @return Owning handle or the exact discovery or open error.
 * @throws std::bad_alloc If discovery or the owning connection cannot allocate.
 */
Result<DeviceHandle> Context::Open(std::uint16_t vendorId, std::uint16_t productId) const {
    auto device = Find(vendorId, productId);
    if (!device) {
        return Result<DeviceHandle>::Failure(device.GetError());
    }
    return device.GetValue().Open();
}

/**
 * @brief Expose the borrowed context without changing its ownership.
 * @return The native context, or null for a moved-from Context.
 */
libusb_context* Context::GetNativeHandle() const noexcept {
    return context_.get();
}

#if defined(XOS_USB_HAS_LIBUSB)

namespace {

/**
 * @brief Free an enumeration array and all references stored in it.
 * @param devices List returned by libusb_get_device_list.
 */
void FreeDeviceList(libusb_device** devices) noexcept {
    libusb_free_device_list(devices, 1);
}

/**
 * @brief Read cached metadata from a device that has not been opened.
 * @param device Device reference retained by the enumeration list.
 * @return Device metadata or the descriptor error.
 */
Result<DeviceInfo> ReadDeviceInfo(libusb_device* device) noexcept {
    libusb_device_descriptor descriptor{};
    const int code = libusb_get_device_descriptor(device, &descriptor);
    if (code < 0) {
        return Result<DeviceInfo>::Failure(Detail::MakeBackendError(code, "Read device descriptor"));
    }
    return Result<DeviceInfo>::Success({
        .vendor_id_ = descriptor.idVendor,
        .product_id_ = descriptor.idProduct,
        .device_version_ = descriptor.bcdDevice,
        .usb_version_ = descriptor.bcdUSB,
        .bus_ = libusb_get_bus_number(device),
        .address_ = libusb_get_device_address(device),
        .device_class_ = descriptor.bDeviceClass,
        .device_subclass_ = descriptor.bDeviceSubClass,
        .device_protocol_ = descriptor.bDeviceProtocol,
        .configuration_count_ = descriptor.bNumConfigurations,
        .manufacturer_index_ = descriptor.iManufacturer,
        .product_index_ = descriptor.iProduct,
        .serial_index_ = descriptor.iSerialNumber,
    });
}

}  // namespace

/**
 * @brief Check for a linked libusb backend.
 * @return True in this build.
 */
bool Context::HasBackend() noexcept {
    return true;
}

/**
 * @brief Initialize libusb with an explicit discovery setting.
 * @param discoverDevices Whether enumeration and hotplug are enabled.
 * @return Owning context or the libusb initialization error.
 * @throws std::bad_alloc If shared ownership cannot be allocated.
 */
Result<Context> Context::Create(bool discoverDevices) {
    libusb_context* context = nullptr;
    libusb_init_option disableDiscovery{};
    disableDiscovery.option = LIBUSB_OPTION_NO_DEVICE_DISCOVERY;
    const int code = libusb_init_context(
        &context, discoverDevices ? nullptr : &disableDiscovery, discoverDevices ? 0 : 1);
    if (code < 0) {
        return Result<Context>::Failure(Detail::MakeBackendError(code, "Initialize USB"));
    }
    return Result<Context>::Success(
        Context(std::shared_ptr<libusb_context>(context, &libusb_exit), discoverDevices));
}

/**
 * @brief Retain visible devices independently of the enumeration array.
 * @return Snapshot of devices with cached descriptors, or an enumeration error.
 * @throws std::bad_alloc If the snapshot or a retained reference cannot be allocated.
 */
Result<std::vector<Device>> Context::ListDevices() const {
    if (!context_) {
        return Result<std::vector<Device>>::Failure({ErrorCode::DISCONNECTED, "List USB devices"});
    }
    if (!discover_devices_) {
        return Result<std::vector<Device>>::Failure({ErrorCode::UNSUPPORTED, "List USB devices"});
    }

    libusb_device** devices = nullptr;
    const auto count = libusb_get_device_list(context_.get(), &devices);
    if (count < 0) {
        return Result<std::vector<Device>>::Failure(
            Detail::MakeBackendError(static_cast<int>(count), "List USB devices"));
    }
    const std::unique_ptr<libusb_device*, decltype(&FreeDeviceList)> list(devices, &FreeDeviceList);
    std::vector<Device> result;
    result.reserve(static_cast<std::size_t>(count));
    for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index) {
        auto info = ReadDeviceInfo(devices[index]);
        if (!info) {
            // A device can detach after the OS took its enumeration snapshot.
            if (info.GetError().code_ == ErrorCode::DISCONNECTED) {
                continue;
            }
            return Result<std::vector<Device>>::Failure(info.GetError());
        }
        auto retained = std::shared_ptr<libusb_device>(
            libusb_ref_device(devices[index]),
            [owner = context_](libusb_device* device) {
                // Unref the device before allowing the captured context to exit.
                libusb_unref_device(device);
            });
        result.push_back(Device(std::move(retained), info.GetValue()));
    }
    return Result<std::vector<Device>>::Success(std::move(result));
}

/**
 * @brief Attach libusb to a connection already authorized by the OS.
 * @param systemDevice Borrowed system handle whose lifetime is controlled by the caller.
 * @return Open USB connection or the backend error.
 * @throws std::bad_alloc If the connection state cannot be allocated.
 */
Result<DeviceHandle> Context::WrapSystemDevice(std::intptr_t systemDevice) const {
    if (!context_) {
        return Result<DeviceHandle>::Failure({ErrorCode::DISCONNECTED, "Wrap USB system handle"});
    }
    libusb_device_handle* handle = nullptr;
    const int code = libusb_wrap_sys_device(context_.get(), systemDevice, &handle);
    if (code < 0) {
        return Result<DeviceHandle>::Failure(Detail::MakeBackendError(code, "Wrap USB system handle"));
    }
    return Result<DeviceHandle>::Success(DeviceHandle::Adopt(context_, handle));
}

/**
 * @brief Query hotplug capability on an active discovery context.
 * @return True when the linked backend offers hotplug and discovery is enabled.
 */
bool Context::SupportsHotplug() const noexcept {
    return context_ && discover_devices_ && libusb_has_capability(LIBUSB_CAP_HAS_HOTPLUG);
}

/**
 * @brief Pump events for this context with a caller-selected wait limit.
 * @param wait Nonnegative time in milliseconds, up to the maximum libusb transfer timeout.
 * @return Event handling status.
 */
Result<void> Context::HandleEvents(std::chrono::milliseconds wait) const {
    if (!context_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, "Handle USB events"});
    }
    if (!std::in_range<unsigned int>(wait.count())) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, "Handle USB events"});
    }
    timeval nativeWait{};
    nativeWait.tv_sec = static_cast<decltype(nativeWait.tv_sec)>(wait.count() / 1000);
    nativeWait.tv_usec = static_cast<decltype(nativeWait.tv_usec)>((wait.count() % 1000) * 1000);
    return Detail::MakeStatus(
        libusb_handle_events_timeout_completed(context_.get(), &nativeWait, nullptr),
        "Handle USB events");
}

#else

/**
 * @brief Report that this build has no linked USB backend.
 * @return False in this build.
 */
bool Context::HasBackend() noexcept {
    return false;
}

/**
 * @brief Report that USB host initialization is unavailable.
 * @param discoverDevices Unused discovery preference.
 * @return An UNSUPPORTED result.
 */
Result<Context> Context::Create([[maybe_unused]] bool discoverDevices) {
    return Result<Context>::Failure({ErrorCode::UNSUPPORTED, "Initialize USB"});
}

/**
 * @brief Report that USB host enumeration is unavailable.
 * @return An UNSUPPORTED result.
 */
Result<std::vector<Device>> Context::ListDevices() const {
    return Result<std::vector<Device>>::Failure({ErrorCode::UNSUPPORTED, "List USB devices"});
}

/**
 * @brief Report that opening a system USB handle is unavailable.
 * @param systemDevice Unused OS handle.
 * @return An UNSUPPORTED result.
 */
Result<DeviceHandle> Context::WrapSystemDevice([[maybe_unused]] std::intptr_t systemDevice) const {
    return Result<DeviceHandle>::Failure({ErrorCode::UNSUPPORTED, "Wrap USB system handle"});
}

/**
 * @brief Report that USB hotplug is unavailable.
 * @return False.
 */
bool Context::SupportsHotplug() const noexcept {
    return false;
}

/**
 * @brief Report that there is no USB event backend.
 * @param wait Unused wait time.
 * @return An UNSUPPORTED result.
 */
Result<void> Context::HandleEvents([[maybe_unused]] std::chrono::milliseconds wait) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Handle USB events"});
}

#endif

}  // namespace XOS::Usb
