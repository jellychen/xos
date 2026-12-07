/**
 * @file device-inventory.h
 * @brief Reuses discovered USB devices until the operating system reports a topology change.
 */

#ifndef XOS_USB_DEVICE_INVENTORY_H
#define XOS_USB_DEVICE_INVENTORY_H

#include "device-snapshot.h"

namespace XOS::Usb {

namespace Detail {
class DiscoveryWatch;
}

/**
 * @brief Maintains a reusable USB device snapshot without starting a polling thread.
 * @details Serialize calls on the same inventory. Returned snapshots own their data and remain
 *          valid across changes. Backends without notifications scan on each inventory query.
 */
class DeviceInventory final {
public:

    /**
     * @brief Set up repeated USB discovery.
     * @return An inventory or UNSUPPORTED when the build has no USB backend.
     * @throws std::bad_alloc If native watch state cannot be allocated.
     */
    [[nodiscard]] static Result<DeviceInventory> Create();

    /**
     * @brief Release cached device references and any OS notification registration.
     */
    ~DeviceInventory();

    /**
     * @brief Move discovery and watch ownership.
     * @param other Inventory to move from.
     */
    DeviceInventory(DeviceInventory&& other) noexcept;

    /**
     * @brief Replace this inventory with another.
     * @param other Inventory to move from.
     * @return This inventory after replacement.
     */
    DeviceInventory& operator=(DeviceInventory&& other) noexcept;

    /**
     * @brief Get devices, refreshing when the backend reports a change.
     * @return An owning snapshot or a discovery error.
     * @throws std::bad_alloc If a new snapshot cannot be allocated.
     */
    [[nodiscard]] Result<DeviceSnapshot> GetDevices();

    /**
     * @brief Find the first matching device, refreshing the inventory when needed.
     * @param vendorId USB vendor identifier.
     * @param productId USB product identifier.
     * @return An owning device reference, NOT_FOUND, or a discovery error.
     * @throws std::bad_alloc If discovery must allocate new device records.
     */
    [[nodiscard]] Result<Device> Find(std::uint16_t vendorId, std::uint16_t productId);

    /**
     * @brief Force a system scan, including any USB changes not yet delivered as notifications.
     * @return An owning snapshot or a discovery error.
     * @throws std::bad_alloc If a new snapshot or notification registration cannot be allocated.
     */
    [[nodiscard]] Result<DeviceSnapshot> Refresh();

private:

    /**
     * @brief Adopt an optional platform watch.
     * @param watch Watch armed before the first discovery, or null for direct scans.
     */
    explicit DeviceInventory(std::unique_ptr<Detail::DiscoveryWatch>&& watch) noexcept;

    /**
     * @brief An optional OS notification source used to detect changes.
     */
    std::unique_ptr<Detail::DiscoveryWatch> watch_;

    /**
     * @brief Shared device records for the current generation, when a watch is active.
     */
    std::shared_ptr<const std::vector<Device>> devices_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_INVENTORY_H
