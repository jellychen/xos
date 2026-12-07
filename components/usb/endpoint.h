/**
 * @file endpoint.h
 * @brief Describes a USB endpoint and the interface that owns it.
 */

#ifndef XOS_USB_ENDPOINT_H
#define XOS_USB_ENDPOINT_H

#include <cstdint>

namespace XOS::Usb {

/**
 * @brief Transfer type carried in the low two bits of an endpoint descriptor.
 */
enum class TransferType : std::uint8_t {
    /**
     * @brief Setup, data, and status transactions.
     */
    CONTROL = 0,
    /**
     * @brief Periodic traffic with reserved bandwidth.
     */
    ISOCHRONOUS = 1,
    /**
     * @brief Non-periodic data transfers.
     */
    BULK = 2,
    /**
     * @brief Periodic traffic with bounded service intervals.
     */
    INTERRUPT = 3,
};

/**
 * @brief Endpoint descriptor fields used to select and configure a data transfer.
 */
struct Endpoint {
    /**
     * @brief Value passed to SetConfiguration() for this configuration.
     */
    std::uint8_t configuration_ = 0;

    /**
     * @brief Interface number and alternate setting containing the endpoint.
     */
    std::uint8_t interface_number_   = 0;
    std::uint8_t alternate_setting_ = 0;

    /**
     * @brief Endpoint address, including the direction bit.
     */
    std::uint8_t address_ = 0;

    /**
     * @brief Transfer type advertised by the endpoint.
     */
    TransferType type_ = TransferType::CONTROL;

    /**
     * @brief Maximum bytes in a packet, excluding high-bandwidth transaction bits.
     */
    std::uint16_t max_packet_size_ = 0;

    /**
     * @brief Raw bInterval value, whose interpretation depends on USB speed and type.
     */
    std::uint8_t interval_ = 0;

    /**
     * @brief Check the endpoint direction.
     * @return True for device-to-host transfers.
     */
    [[nodiscard]] constexpr bool IsIn() const noexcept {
        return (address_ & 0x80) != 0;
    }
};

}  // namespace XOS::Usb

#endif  // XOS_USB_ENDPOINT_H
