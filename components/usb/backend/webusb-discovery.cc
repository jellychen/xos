/**
 * @file webusb-discovery.cc
 * @brief Enumerates browser-authorized devices without opening them.
 */

#include "descriptor.h"
#include "discovery.h"
#include "webusb-connection.h"

#include <utility>

namespace XOS::Usb::Detail {
namespace {

using emscripten::val;

/**
 * @brief Read a browser's major, minor, and subminor USB version fields as BCD.
 * @param device Browser USBDevice object.
 * @param major Name of the major version property.
 * @param minor Name of the minor version property.
 * @param subminor Name of the subminor version property.
 * @return USB BCD version number.
 */
std::uint16_t
Version(const val& device, const char* major, const char* minor, const char* subminor) {
    return static_cast<std::uint16_t>(
        (device[major].as<unsigned int>() << 8) | (device[minor].as<unsigned int>() << 4) |
        device[subminor].as<unsigned int>());
}

/**
 * @brief Holds the browser identity for an authorized USB device.
 */
class WebDevice final : public DeviceState {
public:

    /**
     * @brief Retain an authorized WebUSB object.
     * @param device Browser USBDevice to move into this reference.
     */
    explicit WebDevice(val device) noexcept : device_(std::move(device)) {
    }

    /**
     * @brief Open the same browser USB object that was enumerated.
     * @return Owning connection or native error.
     */
    Result<std::unique_ptr<Connection>> Open() const override {
        return OpenWebDevice(device_);
    }

    /**
     * @brief Read a complete configuration descriptor through WebUSB.
     * @param index Descriptor index advertised by the device.
     * @return Raw configuration data or the browser's error.
     */
    Result<std::vector<std::uint8_t>> ConfigurationBytes(std::uint8_t index) const override {
        auto connection = Open();
        if (!connection) {
            return Result<std::vector<std::uint8_t>>::Failure(connection.GetError());
        }
        return ReadConfiguration(*connection.GetValue(), index);
    }

private:

    /**
     * @brief Browser-identified USBDevice object retained while this reference lives.
     */
    val device_;
};

}  // namespace

/**
 * @brief Report that the WebUSB backend is compiled into this build.
 * @return True.
 */
bool HasNativeBackend() noexcept {
    return true;
}

/**
 * @brief Enumerate devices already authorized for the current browser origin.
 * @param filter Optional USB identifier pair for first-match discovery.
 * @param complete Optional output indicating whether enumeration completed without skipped records.
 * @return Browser-visible references or the discovery error.
 */
Result<std::vector<Device>> Scan(const DeviceFilter* filter, bool* complete) {
    if (complete) {
        *complete = true;
    }

    auto scanned = ListWebDevices();
    if (!scanned) {
        return Result<std::vector<Device>>::Failure(scanned.GetError());
    }
    std::vector<Device> devices;
    const auto&         browserDevices = scanned.GetValue();
    const auto          count          = browserDevices["length"].as<unsigned int>();
    devices.reserve(filter ? 1 : count);
    for (unsigned int index = 0; index < count; ++index) {
        auto       device  = browserDevices[index];
        const auto vendor  = device["vendorId"].as<std::uint16_t>();
        const auto product = device["productId"].as<std::uint16_t>();
        if (filter && !filter->Matches(vendor, product)) {
            continue;
        }
        const DeviceInfo info{
            .vendor_id_      = vendor,
            .product_id_     = product,
            .device_version_ = Version(
                device, "deviceVersionMajor", "deviceVersionMinor", "deviceVersionSubminor"),
            .usb_version_ =
                Version(device, "usbVersionMajor", "usbVersionMinor", "usbVersionSubminor"),
            .device_class_        = device["deviceClass"].as<std::uint8_t>(),
            .device_subclass_     = device["deviceSubclass"].as<std::uint8_t>(),
            .device_protocol_     = device["deviceProtocol"].as<std::uint8_t>(),
            .configuration_count_ = device["configurations"]["length"].as<std::uint8_t>(),
        };
        devices.push_back(DeviceState::Make(info, std::make_shared<WebDevice>(std::move(device))));
        if (filter) {
            break;
        }
    }
    return Result<std::vector<Device>>::Success(std::move(devices));
}

/**
 * @brief Report that WebUSB authorizes devices as JavaScript objects rather than integer handles.
 * @param value Unused OS handle.
 * @return An unsupported operation.
 */
Result<std::unique_ptr<Connection>> Wrap([[maybe_unused]] std::intptr_t value) {
    return Result<std::unique_ptr<Connection>>::Failure(
        {ErrorCode::UNSUPPORTED, "Open USB system descriptor"});
}

}  // namespace XOS::Usb::Detail
