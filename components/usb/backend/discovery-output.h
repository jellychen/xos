/**
 * @file discovery-output.h
 * @brief Receives enumerated devices into either a complete list or a single match.
 */

#ifndef XOS_USB_BACKEND_DISCOVERY_OUTPUT_H
#define XOS_USB_BACKEND_DISCOVERY_OUTPUT_H

#include "../device.h"

#include <optional>
#include <utility>

namespace XOS::Usb::Detail {

/**
 * @brief Writes device records directly to the caller's expected result storage.
 */
class DiscoveryOutput final {
public:

    /**
     * @brief Collect every matching record in a device list.
     * @param devices List owned by the scan wrapper.
     */
    explicit DiscoveryOutput(std::vector<Device>& devices) noexcept : devices_(&devices) {
    }

    /**
     * @brief Store a single matched device without allocating a list.
     * @param device Optional device owned by the scan wrapper.
     */
    explicit DiscoveryOutput(std::optional<Device>& device) noexcept : device_(&device) {
    }

    /**
     * @brief Reserve space when the backend already knows how many devices it will enumerate.
     * @param count Number of visible device records.
     */
    void Reserve(std::size_t count) const {
        if (devices_) {
            devices_->reserve(count);
        }
    }

    /**
     * @brief Transfer one discovered device to the active output.
     * @param device Discovered record to consume.
     */
    void Add(Device&& device) const {
        if (devices_) {
            devices_->push_back(std::move(device));
        } else {
            device_->emplace(std::move(device));
        }
    }

private:

    /**
     * @brief List result for a full scan, or null for a first match.
     */
    std::vector<Device>* devices_ = nullptr;

    /**
     * @brief Single-device result for a first-match scan, or null for a full scan.
     */
    std::optional<Device>* device_ = nullptr;
};

}  // namespace XOS::Usb::Detail

#endif  // XOS_USB_BACKEND_DISCOVERY_OUTPUT_H
