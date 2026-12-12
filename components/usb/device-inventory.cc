/**
 * @file device-inventory.cc
 * @brief Publishes immutable USB snapshots and refreshes when topology notifications arrive.
 */

#include "device-inventory.h"

#include "backend/discovery.h"
#include "backend/discovery-watch.h"

#include <utility>

namespace XOS::Usb {

/**
 * @brief Create an inventory with native change detection when supported.
 * @return An owning inventory or UNSUPPORTED.
 * @throws std::bad_alloc If native watch state cannot be allocated.
 */
Result<DeviceInventory> DeviceInventory::Create() {
    if (!Detail::HasNativeBackend()) {
        return Result<DeviceInventory>::Failure({ErrorCode::UNSUPPORTED, "Initialize USB"});
    }
    return Result<DeviceInventory>::Success(DeviceInventory(Detail::WatchDiscovery()));
}

/**
 * @brief Adopt a watch registered before the first device enumeration.
 * @param watch Native watcher, or null for fresh scans.
 */
DeviceInventory::DeviceInventory(std::unique_ptr<Detail::DiscoveryWatch>&& watch) noexcept
    : watch_(std::move(watch)) {
}

/**
 * @brief Drop the watch and current device generation.
 */
DeviceInventory::~DeviceInventory() = default;

/**
 * @brief Move an inventory and its device generation.
 * @param other Inventory whose ownership is transferred.
 */
DeviceInventory::DeviceInventory(DeviceInventory&& other) noexcept = default;

/**
 * @brief Replace the current inventory and its registration.
 * @param other Inventory whose ownership is transferred.
 * @return This object.
 */
DeviceInventory& DeviceInventory::operator=(DeviceInventory&& other) noexcept = default;

/**
 * @brief Copy a snapshot owner when its watch reports no changes.
 * @return Existing or newly scanned devices, or a discovery error.
 * @throws std::bad_alloc If a refresh cannot allocate its watch or records.
 */
Result<DeviceSnapshot> DeviceInventory::GetDevices() {
    if (devices_ && watch_ && watch_->IsUnchanged()) {
        return Result<DeviceSnapshot>::Success(DeviceSnapshot(devices_));
    }
    return Refresh();
}

/**
 * @brief Search cached records when monitored, or scan for the first match.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @return Matching device or a discovery or lookup error.
 * @throws std::bad_alloc If discovery must allocate new device records.
 */
Result<Device> DeviceInventory::Find(std::uint16_t vendorId, std::uint16_t productId) {
    if (!watch_) {
        return Detail::FindDevice(vendorId, productId);
    }
    const auto snapshot = GetDevices();
    if (!snapshot) {
        return Result<Device>::Failure(snapshot.GetError());
    }
    return snapshot.GetValue().Find(vendorId, productId);
}

/**
 * @brief Re-arm native notifications before replacing the current snapshot.
 * @return An owning snapshot or a discovery error.
 * @throws std::bad_alloc If a refresh cannot allocate its watch or records.
 */
Result<DeviceSnapshot> DeviceInventory::Refresh() {
    if (devices_) {
        devices_.reset();
        // Re-arm before scanning so a simultaneous arrival is visible to the next query.
        watch_ = Detail::WatchDiscovery();
    }
    bool complete = false;
    auto scanned  = Detail::ListDevices(&complete);
    if (!scanned) {
        return Result<DeviceSnapshot>::Failure(scanned.GetError());
    }
    auto devices = std::make_shared<const std::vector<Device>>(std::move(scanned).GetValue());
    if (watch_) {
        if (complete) {
            devices_ = devices;
        } else {
            // The next query must scan again even if no topology event was reported.
            watch_ = Detail::WatchDiscovery();
        }
    }
    return Result<DeviceSnapshot>::Success(DeviceSnapshot(devices));
}

}  // namespace XOS::Usb
