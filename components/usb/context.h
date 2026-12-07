/**
 * @file context.h
 * @brief Creates an independent USB session and discovers USB devices.
 */

#ifndef XOS_USB_CONTEXT_H
#define XOS_USB_CONTEXT_H

#include "device.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

struct libusb_context;

namespace XOS::Usb {

/**
 * @brief Owns a libusb context shared by all devices and handles obtained through it.
 */
class Context final {
public:

    /**
     * @brief Check whether this build includes a USB backend.
     * @return True when libusb is linked. Hardware or permission failures can still occur.
     */
    [[nodiscard]] static bool HasBackend() noexcept;

    /**
     * @brief Create an independent libusb context.
     * @param discoverDevices Set false when the OS grants access through an existing descriptor,
     *                        as on Android. This mode also disables native hotplug.
     * @return A new context, or the backend initialization error.
     * @throws std::bad_alloc If the context owner cannot be allocated.
     */
    [[nodiscard]] static Result<Context> Create(bool discoverDevices = true);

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
     * @param systemDevice Platform value accepted by libusb_wrap_sys_device. On Android, pass
     *                     UsbDeviceConnection.getFileDescriptor() and keep the connection open
     *                     until the returned handle is destroyed.
     * @return The connection, or the backend error. Ownership of systemDevice stays with the caller.
     * @throws std::bad_alloc If the owning connection cannot be allocated.
     */
    [[nodiscard]] Result<DeviceHandle> WrapSystemDevice(std::intptr_t systemDevice) const;

    /**
     * @brief Check whether libusb can deliver hotplug callbacks for this context.
     * @return True when discovery is enabled and the backend reports hotplug support.
     */
    [[nodiscard]] bool SupportsHotplug() const noexcept;

    /**
     * @brief Dispatch pending native transfer and hotplug callbacks on the calling thread.
     * @param wait Maximum wait in milliseconds. Zero polls without waiting.
     * @return Success or the native event handling error.
     * @pre Call outside libusb callbacks. The caller controls event-loop scheduling.
     */
    [[nodiscard]] Result<void> HandleEvents(std::chrono::milliseconds wait = {}) const;

    /**
     * @brief Borrow the context for calls from native.h.
     * @return A libusb context pointer valid while a copy of this context remains alive.
     */
    [[nodiscard]] libusb_context* GetNativeHandle() const noexcept;

private:

    /**
     * @brief Adopt a newly initialized context.
     * @param context Owning pointer that calls libusb_exit at final release.
     * @param discoverDevices Whether this context enabled ordinary enumeration.
     */
    Context(std::shared_ptr<libusb_context>&& context, bool discoverDevices) noexcept;

    /**
     * @brief The context shared with all devices and connections it created.
     */
    std::shared_ptr<libusb_context> context_;

    /**
     * @brief Whether the backend was allowed to enumerate devices and monitor hotplug.
     */
    bool discover_devices_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_CONTEXT_H
