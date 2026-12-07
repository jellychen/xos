/**
 * @file device.cc
 * @brief Manages retained USB device references and reads endpoint metadata.
 */

#include "device.h"

#if defined(XOS_USB_HAS_LIBUSB)
#include "backend-error.h"
#include "native.h"
#endif

#include <utility>

namespace XOS::Usb {

/**
 * @brief Store a retained device and its metadata.
 * @param device Owning device reference retaining its originating context.
 * @param info Cached device descriptor and topology.
 */
Device::Device(std::shared_ptr<libusb_device>&& device, const DeviceInfo& info) noexcept
    : device_(std::move(device)), info_(info) {
}

/**
 * @brief Access metadata captured during USB enumeration.
 * @return Metadata valid during this reference's lifetime.
 */
const DeviceInfo& Device::GetInfo() const noexcept {
    return info_;
}

/**
 * @brief Expose the native device for interoperation with libusb.
 * @return Borrowed device pointer, or null for a moved-from Device.
 */
libusb_device* Device::GetNativeHandle() const noexcept {
    return device_.get();
}

#if defined(XOS_USB_HAS_LIBUSB)

/**
 * @brief Walk each interface, alternate setting, and endpoint in a configuration.
 * @param configurationIndex Zero-based index for the configuration descriptor.
 * @return Endpoint list with ownership independent of the descriptor.
 * @throws std::bad_alloc If the endpoint list cannot be allocated.
 */
Result<std::vector<Endpoint>> Device::GetEndpoints(std::uint8_t configurationIndex) const {
    if (!device_) {
        return Result<std::vector<Endpoint>>::Failure({ErrorCode::DISCONNECTED, "List USB endpoints"});
    }
    libusb_config_descriptor* configuration = nullptr;
    const int code = libusb_get_config_descriptor(device_.get(), configurationIndex, &configuration);
    if (code < 0) {
        return Result<std::vector<Endpoint>>::Failure(
            Detail::MakeBackendError(code, "Read USB configuration descriptor"));
    }
    const std::unique_ptr<libusb_config_descriptor, decltype(&libusb_free_config_descriptor)>
        descriptor(configuration, &libusb_free_config_descriptor);

    std::vector<Endpoint> endpoints;
    for (int index = 0; index < descriptor->bNumInterfaces; ++index) {
        const auto& interface = descriptor->interface[index];
        for (int setting = 0; setting < interface.num_altsetting; ++setting) {
            const auto& alternate = interface.altsetting[setting];
            for (int entry = 0; entry < alternate.bNumEndpoints; ++entry) {
                const auto& endpoint = alternate.endpoint[entry];
                endpoints.push_back({
                    .configuration_ = descriptor->bConfigurationValue,
                    .interface_number_ = alternate.bInterfaceNumber,
                    .alternate_setting_ = alternate.bAlternateSetting,
                    .address_ = endpoint.bEndpointAddress,
                    .type_ = static_cast<TransferType>(endpoint.bmAttributes &
                                                       LIBUSB_TRANSFER_TYPE_MASK),
                    .max_packet_size_ = static_cast<std::uint16_t>(endpoint.wMaxPacketSize & 0x7ff),
                    .interval_ = endpoint.bInterval,
                });
            }
        }
    }
    return Result<std::vector<Endpoint>>::Success(std::move(endpoints));
}

/**
 * @brief Open the specific retained device and keep its context in scope.
 * @return New owning connection or the libusb open error.
 * @throws std::bad_alloc If the connection state cannot be allocated.
 */
Result<DeviceHandle> Device::Open() const {
    if (!device_) {
        return Result<DeviceHandle>::Failure({ErrorCode::DISCONNECTED, "Open USB device"});
    }
    libusb_device_handle* handle = nullptr;
    const int code = libusb_open(device_.get(), &handle);
    if (code < 0) {
        return Result<DeviceHandle>::Failure(Detail::MakeBackendError(code, "Open USB device"));
    }
    return Result<DeviceHandle>::Success(DeviceHandle::Adopt(device_, handle));
}

#else

/**
 * @brief Report that reading endpoint descriptors is unavailable.
 * @param configurationIndex Unused descriptor index.
 * @return An UNSUPPORTED result.
 */
Result<std::vector<Endpoint>> Device::GetEndpoints(
    [[maybe_unused]] std::uint8_t configurationIndex) const {
    return Result<std::vector<Endpoint>>::Failure({ErrorCode::UNSUPPORTED, "List USB endpoints"});
}

/**
 * @brief Report that opening devices is unavailable.
 * @return An UNSUPPORTED result.
 */
Result<DeviceHandle> Device::Open() const {
    return Result<DeviceHandle>::Failure({ErrorCode::UNSUPPORTED, "Open USB device"});
}

#endif

}  // namespace XOS::Usb
