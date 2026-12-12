/**
 * @file discovery.h
 * @brief Declares the platform discovery, device ownership, and descriptor boundary.
 */

#ifndef XOS_USB_BACKEND_DISCOVERY_H
#define XOS_USB_BACKEND_DISCOVERY_H

#include "../device.h"
#include "connection.h"
#include "discovery-output.h"

namespace XOS::Usb::Detail {

/**
 * @brief Restricts enumeration to the first matching device when supplied.
 */
struct DeviceFilter {
    /**
     * @brief Vendor and product numbers from the USB device descriptor.
     */
    std::uint16_t vendor_id_;
    std::uint16_t product_id_;

    /**
     * @brief Match the device's USB identifiers.
     * @param vendorId ID supplied by the device.
     * @param productId Product ID supplied by the device.
     * @return True when both identifiers match.
     */
    [[nodiscard]] bool Matches(std::uint16_t vendorId, std::uint16_t productId) const noexcept {
        return vendor_id_ == vendorId && product_id_ == productId;
    }
};

/**
 * @brief Holds a stable platform identifier or retained native reference for an enumerated device.
 */
class DeviceState {
public:

    /**
     * @brief Release the platform identity stored by the subclass.
     */
    virtual ~DeviceState() = default;

    /**
     * @brief Combine cached USB metadata with its native identity.
     * @param info Cached device descriptor and topology.
     * @param state Owning identity of the same device.
     * @return Copyable device reference.
     */
    static Device Make(const DeviceInfo& info, std::shared_ptr<const DeviceState>&& state) noexcept;

    /**
     * @brief Open this device for I/O.
     * @return Owning platform connection or the open error.
     */
    virtual Result<std::unique_ptr<Connection>> Open() const = 0;

    /**
     * @brief Obtain the complete wire-format configuration descriptor.
     * @param index Zero-based descriptor index.
     * @return Descriptor bytes or a read error.
     */
    virtual Result<std::vector<std::uint8_t>> ConfigurationBytes(std::uint8_t index) const = 0;
};

/**
 * @brief Check whether a platform backend was built.
 * @return True when native USB access is available.
 */
[[nodiscard]] bool HasNativeBackend() noexcept;

/**
 * @brief Enumerate USB devices visible through the system.
 * @param output Caller-owned result storage.
 * @param filter Optional VID/PID filter. Stops after the first match when set.
 * @param complete Optional output. False when transient discovery errors made the list partial.
 * @return Success or the discovery error.
 */
[[nodiscard]] Result<void> Scan(DiscoveryOutput output, const DeviceFilter* filter, bool* complete);

/**
 * @brief Collect all visible devices into a list.
 * @param complete Optional output for a partial list.
 * @return Enumerated devices or the OS error.
 */
[[nodiscard]] Result<std::vector<Device>> ListDevices(bool* complete = nullptr);

/**
 * @brief Find the first matching device without allocating a result list.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @return Matched device, NOT_FOUND, or the discovery error.
 */
[[nodiscard]] Result<Device> FindDevice(std::uint16_t vendorId, std::uint16_t productId);

/**
 * @brief Open a platform-authorized descriptor without enumeration.
 * @param value OS descriptor or handle borrowed for the call.
 * @return An owned connection or a platform error.
 */
[[nodiscard]] Result<std::unique_ptr<Connection>> Wrap(std::intptr_t value);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_DISCOVERY_H
