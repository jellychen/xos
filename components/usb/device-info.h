/**
 * @file device-info.h
 * @brief Describes a USB device without opening it.
 */

#ifndef XOS_USB_DEVICE_INFO_H
#define XOS_USB_DEVICE_INFO_H

#include "speed.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace XOS::Usb {

/**
 * @brief Cached descriptor and topology fields available during enumeration.
 */
struct DeviceInfo {
    /**
     * @brief Device vendor and product identifiers.
     */
    std::uint16_t vendor_id_  = 0;
    std::uint16_t product_id_ = 0;

    /**
     * @brief Device release and USB specification version, in binary-coded decimal.
     */
    std::uint16_t device_version_ = 0;
    std::uint16_t usb_version_    = 0;

    /**
     * @brief Bus and address assigned by the OS for this connection.
     */
    std::uint8_t bus_     = 0;
    std::uint8_t address_ = 0;

    /**
     * @brief Negotiated speed, which may differ from the device's advertised USB version.
     */
    Speed speed_ = Speed::UNKNOWN;

    /**
     * @brief Raw bMaxPacketSize0 field. At SuperSpeed it stores a base-two exponent.
     */
    std::uint8_t control_packet_size_ = 0;

    /**
     * @brief USB hub port path from the root to the device. Use GetPortPath() for the valid
     * entries.
     */
    std::array<std::uint8_t, 7> port_path_{};
    std::uint8_t                port_depth_ = 0;

    /**
     * @brief Borrow the portion of the topology path reported by the backend.
     * @return Port numbers from root to leaf, or an empty view when no path is available.
     */
    [[nodiscard]] std::span<const std::uint8_t> GetPortPath() const& noexcept {
        return std::span(port_path_).first(std::min<std::size_t>(port_depth_, port_path_.size()));
    }

    /**
     * @brief Prevent borrowing the path of a temporary descriptor.
     */
    std::span<const std::uint8_t> GetPortPath() const&& = delete;

    /**
     * @brief Device class, subclass, and protocol from the device descriptor.
     */
    std::uint8_t device_class_    = 0;
    std::uint8_t device_subclass_ = 0;
    std::uint8_t device_protocol_ = 0;

    /**
     * @brief Number of configurations advertised by the device.
     */
    std::uint8_t configuration_count_ = 0;

    /**
     * @brief String descriptor indices. Zero means the string is absent.
     */
    std::uint8_t manufacturer_index_ = 0;
    std::uint8_t product_index_      = 0;
    std::uint8_t serial_index_       = 0;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_INFO_H
