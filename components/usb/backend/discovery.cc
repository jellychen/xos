/**
 * @file discovery.cc
 * @brief Collects backend discovery results without intermediate device lists.
 */

#include "discovery.h"

namespace XOS::Usb::Detail {

/**
 * @brief Collect all visible devices into their final vector.
 * @param complete Optional output for an incomplete inventory.
 * @return Enumerated devices or the OS error.
 */
Result<std::vector<Device>> ListDevices(bool* complete) {
    std::vector<Device> devices;
    const auto          scanned = Scan(DiscoveryOutput(devices), nullptr, complete);
    if (!scanned) {
        return Result<std::vector<Device>>::Failure(scanned.GetError());
    }
    return Result<std::vector<Device>>::Success(std::move(devices));
}

/**
 * @brief Find the first matching device without building a temporary vector.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @return First match, NOT_FOUND, or the OS error.
 */
Result<Device> FindDevice(std::uint16_t vendorId, std::uint16_t productId) {
    const DeviceFilter    filter{vendorId, productId};
    std::optional<Device> found;
    const auto            scanned = Scan(DiscoveryOutput(found), &filter, nullptr);
    if (!scanned) {
        return Result<Device>::Failure(scanned.GetError());
    }
    if (!found) {
        return Result<Device>::Failure({ErrorCode::NOT_FOUND, "Find USB device"});
    }
    return Result<Device>::Success(std::move(*found));
}

}  // namespace XOS::Usb::Detail
