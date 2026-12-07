/**
 * @file device-handle.h
 * @brief Owns an open USB device and provides synchronous transfers.
 */

#ifndef XOS_USB_DEVICE_HANDLE_H
#define XOS_USB_DEVICE_HANDLE_H

#include "control-request.h"
#include "error.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

struct libusb_device_handle;

namespace XOS::Usb {

class Context;
class Device;

namespace Detail {
struct Session;
}  // namespace Detail

/**
 * @brief A move-only USB connection. Closing it releases all interfaces claimed through it.
 * @details Serialize configuration and interface management with transfers on the same handle.
 *          Finish native asynchronous transfers before destroying or replacing the handle.
 */
class DeviceHandle final {
public:

    /**
     * @brief Release claimed interfaces and close the connection.
     */
    ~DeviceHandle();

    /**
     * @brief Move ownership of an open connection.
     * @param other Connection to move from.
     */
    DeviceHandle(DeviceHandle&& other) noexcept;

    /**
     * @brief Close this connection and take ownership of another.
     * @param other Connection to move from.
     * @return This connection.
     */
    DeviceHandle& operator=(DeviceHandle&& other) noexcept;

    /**
     * @brief Test if this object still owns an open handle.
     * @return True until ownership is transferred or the connection is closed.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

    /**
     * @brief Release claimed interfaces and close this connection if it is open.
     * @pre If using native I/O, finish all pending transfers before closing.
     */
    void Close() noexcept;

    /**
     * @brief Read the active configuration value.
     * @return Configuration value, or an error. Zero means unconfigured.
     */
    [[nodiscard]] Result<int> GetConfiguration() const;

    /**
     * @brief Select or reinitialize a device configuration.
     * @param configuration Value advertised by the device. Use -1 to unconfigure.
     * @return Success or an error. Release claimed interfaces before changing the configuration.
     */
    [[nodiscard]] Result<void> SetConfiguration(int configuration) const;

    /**
     * @brief Configure automatic kernel-driver detach and reattach.
     * @param enabled Whether claiming may disconnect and later reattach an OS driver.
     * @return Success or an error, including UNSUPPORTED on some backends.
     */
    [[nodiscard]] Result<void> SetAutoDetachKernelDriver(bool enabled = true) const;

    /**
     * @brief Claim an interface before using its endpoints. Repeated calls for the same interface succeed.
     * @param interfaceNumber Interface number from the configuration descriptor, in 0–255.
     * @return Success or an error, such as BUSY when a driver owns the interface.
     */
    [[nodiscard]] Result<void> ClaimInterface(int interfaceNumber) const;

    /**
     * @brief Release an interface early. Closing the handle also releases it.
     * @param interfaceNumber Interface number originally claimed through this handle.
     * @return Success or an error.
     */
    [[nodiscard]] Result<void> ReleaseInterface(int interfaceNumber) const;

    /**
     * @brief Select an alternate setting for a claimed interface.
     * @param interfaceNumber Interface number already claimed through this handle.
     * @param alternateSetting Alternate setting from the interface descriptor.
     * @return Success or an error.
     */
    [[nodiscard]] Result<void> SetAlternateSetting(int interfaceNumber, int alternateSetting) const;

    /**
     * @brief Clear a stall and reset the endpoint data toggle.
     * @param endpoint USB endpoint address including its direction bit.
     * @return Success or an error. Cancel queued transfers before calling.
     */
    [[nodiscard]] Result<void> ClearHalt(std::uint8_t endpoint) const;

    /**
     * @brief Reset the connected device and ask libusb to restore its state.
     * @return Success or an error. Re-enumerate if the backend reports NOT_FOUND.
     */
    [[nodiscard]] Result<void> Reset() const;

    /**
     * @brief Read a device string using the backend ASCII conversion.
     * @param index Nonzero string descriptor index from DeviceInfo.
     * @return The decoded string or a descriptor error.
     * @throws std::bad_alloc If the returned string cannot be allocated.
     */
    [[nodiscard]] Result<std::string> ReadAsciiString(std::uint8_t index) const;

    /**
     * @brief Receive bytes using a bulk endpoint.
     * @param endpoint USB IN endpoint address.
     * @param buffer Writable destination buffer.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> ReadBulk(
        std::uint8_t endpoint,
        std::span<std::uint8_t> buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Send bytes using a bulk endpoint.
     * @param endpoint USB OUT endpoint address.
     * @param buffer Source buffer consumed by the device.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> WriteBulk(
        std::uint8_t endpoint,
        std::span<const std::uint8_t> buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Receive bytes using a interrupt endpoint.
     * @param endpoint USB IN endpoint address.
     * @param buffer Writable destination buffer.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> ReadInterrupt(
        std::uint8_t endpoint,
        std::span<std::uint8_t> buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Send bytes using a interrupt endpoint.
     * @param endpoint USB OUT endpoint address.
     * @param buffer Source buffer consumed by the device.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> WriteInterrupt(
        std::uint8_t endpoint,
        std::span<const std::uint8_t> buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Issue a device-to-host control request.
     * @param request Control request fields in host byte order.
     * @param buffer Writable destination buffer.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or a control transfer error.
     */
    [[nodiscard]] Result<std::size_t> ControlIn(
        const ControlRequest& request,
        std::span<std::uint8_t> buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Issue a host-to-device control request.
     * @param request Control request fields in host byte order.
     * @param buffer Source buffer. An empty span sends a setup-only request.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or a control transfer error.
     */
    [[nodiscard]] Result<std::size_t> ControlOut(
        const ControlRequest& request,
        std::span<const std::uint8_t> buffer = {},
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Borrow the open handle for calls from native.h.
     * @return A pointer valid until the connection closes, or null if it has closed.
     * @pre Leave ownership with this object. Manage native interface claims and releases as pairs.
     */
    [[nodiscard]] libusb_device_handle* GetNativeHandle() const noexcept;

private:

    friend class Context;
    friend class Device;

    /**
     * @brief Adopt an open connection and keep its originating object alive.
     * @param owner Object retaining the originating context.
     * @param handle Native connection to adopt.
     * @return An owning handle.
     * @throws std::bad_alloc If the connection state cannot be allocated.
     */
    [[nodiscard]] static DeviceHandle Adopt(
        const std::shared_ptr<void>& owner,
        libusb_device_handle* handle);

    /**
     * @brief Store an existing owning session.
     * @param session Session to take ownership of.
     */
    explicit DeviceHandle(std::unique_ptr<Detail::Session>&& session) noexcept;

    /**
     * @brief Connection state, including interface claims made through this handle.
     */
    std::unique_ptr<Detail::Session> session_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_HANDLE_H
