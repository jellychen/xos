/**
 * @file descriptor.h
 * @brief Parses USB wire descriptors shared by OS backends.
 */

#ifndef XOS_USB_BACKEND_DESCRIPTOR_H
#define XOS_USB_BACKEND_DESCRIPTOR_H

#include "../configuration.h"
#include "../device-info.h"
#include "../error.h"

#include <span>

namespace XOS::Usb::Detail {

/**
 * @brief Read a USB little-endian field.
 * @param bytes First byte of a validated two-byte field.
 * @return The field in native byte order.
 */
[[nodiscard]] constexpr std::uint16_t ReadLittle16(const std::uint8_t* bytes) noexcept {
    return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
}

/**
 * @brief Decode the fixed-size device descriptor.
 * @param bytes Wire response from the device or operating system.
 * @return Device descriptor fields or an I/O error for malformed data.
 */
[[nodiscard]] Result<DeviceInfo> ParseDevice(std::span<const std::uint8_t> bytes);

/**
 * @brief Decode one configuration, keeping interfaces and alternate settings in wire order.
 * @param bytes Configuration descriptor followed by subordinate descriptors.
 * @param info Device metadata used to interpret the power units.
 * @return Parsed configuration or an I/O error for malformed data.
 * @throws std::bad_alloc If configuration metadata cannot be allocated.
 */
[[nodiscard]] Result<Configuration> ParseConfiguration(
    std::span<const std::uint8_t> bytes,
    const DeviceInfo&             info);

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_DESCRIPTOR_H
