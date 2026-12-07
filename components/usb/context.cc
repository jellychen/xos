/**
 * @file context.cc
 * @brief Routes portable USB discovery to the platform backend.
 */

#include "context.h"

#include "backend/discovery.h"

#include <utility>

namespace XOS::Usb {

/**
 * @brief Configure whether this context may scan the device inventory.
 * @param discoverDevices True for ordinary USB discovery.
 */
Context::Context(bool discoverDevices) noexcept : discover_devices_(discoverDevices) {
}

/**
 * @brief Check whether the current build has an OS backend.
 * @return True for a build with native USB access.
 */
bool Context::HasBackend() noexcept {
    return Detail::HasNativeBackend();
}

/**
 * @brief Construct a context for scanning and opening devices.
 * @return Context or an unsupported error.
 */
Result<Context> Context::Create() {
    if (!HasBackend()) {
        return Result<Context>::Failure({ErrorCode::UNSUPPORTED, "Initialize USB"});
    }
    return Result<Context>::Success(Context(true));
}

/**
 * @brief Construct a context restricted to already authorized device descriptors.
 * @return Context or an unsupported error.
 */
Result<Context> Context::CreateForSystemDevice() {
    if (!HasBackend()) {
        return Result<Context>::Failure({ErrorCode::UNSUPPORTED, "Initialize USB"});
    }
    return Result<Context>::Success(Context(false));
}

/**
 * @brief Scan all currently visible devices.
 * @return Snapshot of devices or the discovery error.
 * @throws std::bad_alloc If device metadata cannot be allocated.
 */
Result<std::vector<Device>> Context::ListDevices() const {
    if (!discover_devices_) {
        return Result<std::vector<Device>>::Failure({ErrorCode::UNSUPPORTED, "List USB devices"});
    }
    return Detail::Scan(nullptr);
}

/**
 * @brief Scan only until the first matching VID and PID is found.
 * @param vendorId USB device vendor ID.
 * @param productId USB device product ID.
 * @return Matching device, discovery error, or NOT_FOUND.
 * @throws std::bad_alloc If the selected device identity cannot be allocated.
 */
Result<Device> Context::Find(std::uint16_t vendorId, std::uint16_t productId) const {
    if (!discover_devices_) {
        return Result<Device>::Failure({ErrorCode::UNSUPPORTED, "Find USB device"});
    }
    const Detail::DeviceFilter filter{vendorId, productId};
    auto                       found = Detail::Scan(&filter);
    if (!found) {
        return Result<Device>::Failure(found.GetError());
    }
    if (found.GetValue().empty()) {
        return Result<Device>::Failure({ErrorCode::NOT_FOUND, "Find USB device"});
    }
    return Result<Device>::Success(std::move(found.GetValue().front()));
}

/**
 * @brief Open the first device with the requested identifiers.
 * @param vendorId USB device vendor ID.
 * @param productId USB device product ID.
 * @return Owning connection or discovery or open error.
 * @throws std::bad_alloc If the device identity or connection cannot be allocated.
 */
Result<DeviceHandle> Context::Open(std::uint16_t vendorId, std::uint16_t productId) const {
    auto found = Find(vendorId, productId);
    if (!found) {
        return Result<DeviceHandle>::Failure(found.GetError());
    }
    return found.GetValue().Open();
}

/**
 * @brief Duplicate or retain an already authorized OS handle through its backend.
 * @param systemDevice USB descriptor supplied by the host app.
 * @return Owning connection or the platform error.
 * @throws std::bad_alloc If the connection object cannot be allocated.
 */
Result<DeviceHandle> Context::WrapSystemDevice(std::intptr_t systemDevice) const {
    auto connection = Detail::Wrap(systemDevice);
    if (!connection) {
        return Result<DeviceHandle>::Failure(connection.GetError());
    }
    return Result<DeviceHandle>::Success(DeviceHandle(std::move(connection).GetValue()));
}

}  // namespace XOS::Usb
