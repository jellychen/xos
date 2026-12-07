/**
 * @file context.h
 * @brief Creates an independent USB session and discovers USB devices.
 */

#ifndef XOS_USB_CONTEXT_H
#define XOS_USB_CONTEXT_H

#include "device.h"

#include <chrono>
#include <cstdint>
#include <vector>

namespace XOS::Usb {

/**
 * @brief Provides portable discovery and connections without starting background work.
 */
class Context final {
public:

    /**
     * @brief Check whether this build includes a USB backend.
     * @return True when an OS backend was built. Hardware or permission failures can still occur.
     */
    [[nodiscard]] static bool HasBackend() noexcept;

    /**
     * @brief Create a context for enumeration and I/O.
     * @return A new context or the backend initialization error.
     */
    [[nodiscard]] static Result<Context> Create();

    /**
     * @brief Create a context for an OS-authorized connection without discovering other devices.
     * @return A new context or an initialization error, including UNSUPPORTED on some backends.
     * @see WrapSystemDevice()
     */
    [[nodiscard]] static Result<Context> CreateForSystemDevice();

    /**
     * @brief Enumerate currently visible devices without opening them.
     * @return A snapshot of devices, possibly empty, or an enumeration error.
     * @throws std::bad_alloc If the snapshot cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Device>> ListDevices() const;

    /**
     * @brief Find the first visible device matching a vendor and product ID.
     * @param vendorId USB vendor ID.
     * @param productId USB product ID.
     * @return The matching device, or an error including NOT_FOUND for an empty match.
     * @throws std::bad_alloc If the enumeration snapshot cannot be allocated.
     */
    [[nodiscard]] Result<Device> Find(std::uint16_t vendorId, std::uint16_t productId) const;

    /**
     * @brief Open the first visible device matching a vendor and product ID.
     * @param vendorId USB vendor ID.
     * @param productId USB product ID.
     * @return The connection, or the specific discovery or opening error.
     * @throws std::bad_alloc If an owning object cannot be allocated.
     */
    [[nodiscard]] Result<DeviceHandle> Open(std::uint16_t vendorId, std::uint16_t productId) const;

    /**
     * @brief Open a device through an OS-authorized handle.
     * @param systemDevice Platform descriptor or handle. On Android, pass
     *                     UsbDeviceConnection.getFileDescriptor() and keep the connection open
     *                     until the returned handle is destroyed.
     * @return The connection, or the backend error. Ownership of systemDevice stays with the
     * caller.
     * @throws std::bad_alloc If the owning connection cannot be allocated.
     */
    [[nodiscard]] Result<DeviceHandle> WrapSystemDevice(std::intptr_t systemDevice) const;

private:

    /**
     * @brief Select ordinary discovery or authorized descriptors only.
     * @param discoverDevices Whether this context permits ordinary enumeration.
     */
    explicit Context(bool discoverDevices) noexcept;

    /**
     * @brief Whether ordinary enumeration is enabled.
     */
    bool discover_devices_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_CONTEXT_H
