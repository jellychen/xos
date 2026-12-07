/**
 * @file control-request.h
 * @brief Represents the setup fields for a USB control transfer.
 */

#ifndef XOS_USB_CONTROL_REQUEST_H
#define XOS_USB_CONTROL_REQUEST_H

#include <cstdint>

namespace XOS::Usb {

/**
 * @brief Host-endian setup fields. ControlIn() and ControlOut() set direction and length.
 */
struct ControlRequest {
    /**
     * @brief USB request type and recipient. The transfer method sets bit 7.
     */
    std::uint8_t request_type_ = 0;

    /**
     * @brief Device or USB class request code.
     */
    std::uint8_t request_ = 0;

    /**
     * @brief Value and index interpreted according to the request.
     */
    std::uint16_t value_ = 0;
    std::uint16_t index_ = 0;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_CONTROL_REQUEST_H
