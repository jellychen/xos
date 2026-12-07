/**
 * @file speed.h
 * @brief Names USB signaling speeds reported by the upstream backend.
 */

#ifndef XOS_USB_SPEED_H
#define XOS_USB_SPEED_H

#include <cstdint>

namespace XOS::Usb {

/**
 * @brief Signaling rate negotiated for the current USB connection.
 */
enum class Speed : std::uint8_t {
    /**
     * @brief The backend could not determine the negotiated speed.
     */
    UNKNOWN,
    /**
     * @brief USB low speed, 1.5 Mbit/s.
     */
    LOW,
    /**
     * @brief USB full speed, 12 Mbit/s.
     */
    FULL,
    /**
     * @brief USB high speed, 480 Mbit/s.
     */
    HIGH,
    /**
     * @brief USB SuperSpeed, 5 Gbit/s.
     */
    SUPER,
    /**
     * @brief USB SuperSpeed Plus, 10 Gbit/s.
     */
    SUPER_PLUS,
    /**
     * @brief USB SuperSpeed Plus with two 10 Gbit/s lanes.
     */
    SUPER_PLUS_X2,
};

}  // namespace XOS::Usb

#endif  // XOS_USB_SPEED_H
