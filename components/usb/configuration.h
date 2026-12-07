/**
 * @file configuration.h
 * @brief Holds an advertised USB configuration and its interface descriptors.
 */

#ifndef XOS_USB_CONFIGURATION_H
#define XOS_USB_CONFIGURATION_H

#include "interface-setting.h"

#include <cstdint>
#include <vector>

namespace XOS::Usb {

/**
 * @brief Owned snapshot of a configuration descriptor and all interface settings.
 */
struct Configuration {
    /**
     * @brief Configuration value passed to DeviceHandle::SetConfiguration().
     */
    std::uint8_t value_;

    /**
     * @brief Name descriptor index, or zero if the configuration is unnamed.
     */
    std::uint8_t string_index_;

    /**
     * @brief Whether the configuration advertises self-power and remote wakeup.
     */
    bool self_powered_;
    bool remote_wakeup_;

    /**
     * @brief Maximum advertised bus power in milliamps at this signaling speed.
     */
    std::uint16_t max_power_milliamps_;

    /**
     * @brief All interface settings, including interfaces without data endpoints.
     */
    std::vector<InterfaceSetting> interfaces_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_CONFIGURATION_H
