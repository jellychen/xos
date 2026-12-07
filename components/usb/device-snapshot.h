/**
 * @file device-snapshot.h
 * @brief Provides an owning USB device snapshot with allocation-free copying and lookup.
 */

#ifndef XOS_USB_DEVICE_SNAPSHOT_H
#define XOS_USB_DEVICE_SNAPSHOT_H

#include "device.h"

#include <memory>
#include <span>

namespace XOS::Usb {

class DeviceInventory;

/**
 * @brief Immutable discovery results that remain valid across subsequent inventory refreshes.
 * @details Copies share the same device storage. A device can disconnect after discovery.
 */
class DeviceSnapshot final {
public:

    /**
     * @brief Get a contiguous read-only view of the snapshot.
     * @return Devices valid while an owning snapshot remains alive.
     */
    [[nodiscard]] std::span<const Device> GetDevices() const& noexcept {
        if (!devices_) {
            return {};
        }
        return *devices_;
    }

    /**
     * @brief Prevent a span from outliving a temporary snapshot.
     */
    std::span<const Device> GetDevices() const&& = delete;

    /**
     * @brief Count the devices in this snapshot.
     * @return Device count, including zero for a moved-from snapshot.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return GetDevices().size();
    }

    /**
     * @brief Start iterating the immutable devices.
     * @return Iterator valid while an owning snapshot remains alive.
     */
    [[nodiscard]] auto begin() const& noexcept {
        return GetDevices().begin();
    }

    /**
     * @brief Get the end of the immutable devices.
     * @return Iterator valid while an owning snapshot remains alive.
     */
    [[nodiscard]] auto end() const& noexcept {
        return GetDevices().end();
    }

    /**
     * @brief Find the first device with the requested identifiers in this snapshot.
     * @param vendorId USB vendor identifier.
     * @param productId USB product identifier.
     * @return An owning device reference or NOT_FOUND.
     */
    [[nodiscard]] Result<Device> Find(std::uint16_t vendorId, std::uint16_t productId) const;

private:

    friend class DeviceInventory;

    /**
     * @brief Share an immutable device vector without copying its elements.
     * @param devices Owning vector containing the original discovery order.
     */
    explicit DeviceSnapshot(const std::shared_ptr<const std::vector<Device>>& devices) noexcept;

    /**
     * @brief One vector shared by the inventory and all snapshots from the same discovery.
     */
    std::shared_ptr<const std::vector<Device>> devices_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_SNAPSHOT_H
