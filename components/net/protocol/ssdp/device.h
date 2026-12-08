/**
 * @file device.h
 * @brief Owning metadata from an SSDP device or service advertisement.
 */

#ifndef NXR_NET_PROTOCOL_SSDP_DEVICE_H
#define NXR_NET_PROTOCOL_SSDP_DEVICE_H

#include <chrono>
#include <optional>
#include <string>

namespace Net {

/**
 * @brief One reply to an SSDP search, identified by its USN, target and description URL.
 */
struct SsdpDevice {
    /**
     * @brief Unique service name carried in the USN header.
     */
    std::string usn_;

    /**
     * @brief Search target advertised by the device, such as a service URN.
     */
    std::string search_target_;

    /**
     * @brief Untrusted description URL advertised by the device. Discovery never fetches it.
     */
    std::string location_;

    /**
     * @brief Optional SERVER header identifying the peer's UPnP implementation.
     */
    std::string server_;

    /**
     * @brief Advertised cache lifetime, absent when the reply supplies no max-age value.
     */
    std::optional<std::chrono::seconds> max_age_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SSDP_DEVICE_H
