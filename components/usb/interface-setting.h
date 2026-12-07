/**
 * @file interface-setting.h
 * @brief Describes one alternate setting of a configured USB interface.
 */

#ifndef XOS_USB_INTERFACE_SETTING_H
#define XOS_USB_INTERFACE_SETTING_H

#include "endpoint.h"

#include <cstdint>
#include <vector>

namespace XOS::Usb {

/**
 * @brief Interface metadata and its endpoints for one alternate setting.
 */
struct InterfaceSetting {
    /**
     * @brief Interface number and alternate setting that select this descriptor.
     */
    std::uint8_t number_;
    std::uint8_t alternate_setting_;

    /**
     * @brief USB class, subclass, and protocol reported by this interface.
     */
    std::uint8_t class_code_;
    std::uint8_t subclass_;
    std::uint8_t protocol_;

    /**
     * @brief Name descriptor index, or zero if the interface is unnamed.
     */
    std::uint8_t string_index_;

    /**
     * @brief Endpoint descriptors for this alternate setting.
     */
    std::vector<Endpoint> endpoints_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_INTERFACE_SETTING_H
