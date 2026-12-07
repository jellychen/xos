/**
 * @file device-handle.h
 * @brief Owns an open USB device and provides synchronous transfers.
 */

#ifndef XOS_USB_DEVICE_HANDLE_H
#define XOS_USB_DEVICE_HANDLE_H

#include "control-request.h"
#include "error.h"
#include "endpoint.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace XOS::Usb {

class Context;
class Device;

namespace Detail {
class Connection;
}  // namespace Detail

/**
 * @brief A move-only USB connection. Closing it releases all interfaces claimed through it.
 * @details Serialize configuration and interface management with transfers on the same handle.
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
     * @brief Claim an interface before using its endpoints. Repeated calls for the same interface
     * succeed.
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
     * @brief Reset the connected device through the OS.
     * @return Success or an error. Re-enumerate if the backend reports NOT_FOUND.
     */
    [[nodiscard]] Result<void> Reset() const;

    /**
     * @brief Read a USB string descriptor as UTF-8.
     * @param index Nonzero string descriptor index.
     * @param languageId USB language ID. Zero uses the first advertised language.
     * @return The decoded string, or the descriptor error.
     * @throws std::bad_alloc If the decoded string cannot be allocated.
     */
    [[nodiscard]] Result<std::string> ReadString(std::uint8_t index, std::uint16_t languageId = 0)
        const;

    /**
     * @brief Receive bytes using a bulk endpoint.
     * @param endpoint USB IN endpoint address.
     * @param buffer Writable destination buffer.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> ReadBulk(
        std::uint8_t              endpoint,
        std::span<std::uint8_t>   buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Send bytes using a bulk endpoint.
     * @param endpoint USB OUT endpoint address.
     * @param buffer Source buffer consumed by the device.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> WriteBulk(
        std::uint8_t                  endpoint,
        std::span<const std::uint8_t> buffer,
        std::chrono::milliseconds     timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Receive bytes using an interrupt endpoint.
     * @param endpoint USB IN endpoint address.
     * @param buffer Writable destination buffer.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> ReadInterrupt(
        std::uint8_t              endpoint,
        std::span<std::uint8_t>   buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Send bytes using an interrupt endpoint.
     * @param endpoint USB OUT endpoint address.
     * @param buffer Source buffer consumed by the device.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or an error with any reported partial progress.
     */
    [[nodiscard]] Result<std::size_t> WriteInterrupt(
        std::uint8_t                  endpoint,
        std::span<const std::uint8_t> buffer,
        std::chrono::milliseconds     timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Issue a device-to-host control request.
     * @param request Control request fields in host byte order.
     * @param buffer Writable destination buffer.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or a control transfer error.
     */
    [[nodiscard]] Result<std::size_t> ControlIn(
        const ControlRequest&     request,
        std::span<std::uint8_t>   buffer,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Issue a host-to-device control request.
     * @param request Control request fields in host byte order.
     * @param buffer Source buffer. An empty span sends a setup-only request.
     * @param timeout Maximum transfer time. Zero permits an indefinite wait.
     * @return Transferred bytes, or a control transfer error.
     */
    [[nodiscard]] Result<std::size_t> ControlOut(
        const ControlRequest&         request,
        std::span<const std::uint8_t> buffer  = {},
        std::chrono::milliseconds     timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Read from a bulk or interrupt endpoint using its descriptor.
     * @param endpoint IN endpoint selected from the active interface setting.
     * @param bytes Destination storage.
     * @param timeout Maximum wait in milliseconds. Zero waits indefinitely.
     * @return Transferred byte count or an error.
     */
    [[nodiscard]] Result<std::size_t> Read(
        const Endpoint&           endpoint,
        std::span<std::uint8_t>   bytes,
        std::chrono::milliseconds timeout = std::chrono::seconds(1)) const;

    /**
     * @brief Write to a bulk or interrupt endpoint using its descriptor.
     * @param endpoint OUT endpoint selected from the active interface setting.
     * @param bytes Source storage.
     * @param timeout Maximum wait in milliseconds. Zero waits indefinitely.
     * @return Transferred byte count or an error.
     */
    [[nodiscard]] Result<std::size_t> Write(
        const Endpoint&               endpoint,
        std::span<const std::uint8_t> bytes,
        std::chrono::milliseconds     timeout = std::chrono::seconds(1)) const;

private:

    friend class Context;
    friend class Device;

    /**
     * @brief Take ownership of a platform USB connection.
     * @param connection Open USB connection.
     */
    explicit DeviceHandle(std::unique_ptr<Detail::Connection>&& connection) noexcept;

    /**
     * @brief Read the first language advertised by the USB device.
     * @return USB language identifier or the descriptor error.
     */
    [[nodiscard]] Result<std::uint16_t> ReadStringLanguage() const;

    /**
     * @brief Platform connection and interface claims.
     */
    std::unique_ptr<Detail::Connection> connection_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_HANDLE_H
