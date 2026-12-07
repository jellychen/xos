/**
 * @file device-snapshot.cc
 * @brief Finds USB devices within an immutable snapshot.
 */

#include "device-snapshot.h"

namespace XOS::Usb {

/**
 * @brief Take shared ownership of an immutable device vector.
 * @param devices Device storage owned by the current inventory or another snapshot.
 */
DeviceSnapshot::DeviceSnapshot(const std::shared_ptr<const std::vector<Device>>& devices) noexcept
    : devices_(devices) {
}

/**
 * @brief Search the existing device records without a system call or allocation.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @return First matching device or NOT_FOUND.
 */
Result<Device> DeviceSnapshot::Find(std::uint16_t vendorId, std::uint16_t productId) const {
    for (const auto& device : GetDevices()) {
        const auto& info = device.GetInfo();
        if (info.vendor_id_ == vendorId && info.product_id_ == productId) {
            return Result<Device>::Success(device);
        }
    }
    return Result<Device>::Failure({ErrorCode::NOT_FOUND, "Find USB device"});
}

}  // namespace XOS::Usb
