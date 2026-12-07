/**
 * @file device-handle.cc
 * @brief Manages USB connections, claimed interfaces, and synchronous transfers.
 */

#include "device-handle.h"

#if defined(XOS_USB_HAS_LIBUSB)
#include "backend-error.h"
#include "native.h"
#endif

#include <array>
#include <bitset>
#include <utility>

namespace XOS::Usb {

namespace Detail {

/**
 * @brief Owns a native handle and keeps its originating context alive through cleanup.
 */
struct Session {
    /**
     * @brief Object holding the context open.
     */
    std::shared_ptr<void> owner_;

    /**
     * @brief Opened native device handle.
     */
    libusb_device_handle* handle_;

    /**
     * @brief Claimed interfaces requiring release before closing the handle.
     */
    std::bitset<256> claimed_;

    /**
     * @brief Release wrapper-owned claims, then close the handle before releasing the context.
     */
    ~Session() {
#if defined(XOS_USB_HAS_LIBUSB)
        for (std::size_t index = 0; index < claimed_.size(); ++index) {
            if (claimed_.test(index)) {
                static_cast<void>(libusb_release_interface(handle_, static_cast<int>(index)));
            }
        }
        libusb_close(handle_);
#endif
    }
};

}  // namespace Detail

/**
 * @brief Store ownership of an initialized connection.
 * @param session Owning connection state.
 */
DeviceHandle::DeviceHandle(std::unique_ptr<Detail::Session>&& session) noexcept
    : session_(std::move(session)) {
}

/**
 * @brief Move the connection, leaving the original handle closed.
 * @param other Connection to move.
 */
DeviceHandle::DeviceHandle(DeviceHandle&& other) noexcept = default;

/**
 * @brief Release any existing connection and take ownership of another.
 * @param other Connection to move.
 * @return This handle.
 */
DeviceHandle& DeviceHandle::operator=(DeviceHandle&& other) noexcept = default;

/**
 * @brief Release the connection and the interfaces it claims.
 */
DeviceHandle::~DeviceHandle() = default;

/**
 * @brief Check that the connection is still owned by this object.
 * @return True if open.
 */
bool DeviceHandle::IsOpen() const noexcept {
    return static_cast<bool>(session_);
}

/**
 * @brief Release the connection without destroying this wrapper.
 */
void DeviceHandle::Close() noexcept {
    session_.reset();
}

/**
 * @brief Borrow the native connection without changing ownership.
 * @return The handle, or null when closed.
 */
libusb_device_handle* DeviceHandle::GetNativeHandle() const noexcept {
    return session_ ? session_->handle_ : nullptr;
}

#if defined(XOS_USB_HAS_LIBUSB)

/**
 * @brief Wrap a successfully opened handle and keep it valid through destruction.
 * @param owner Context owner associated with the handle.
 * @param handle Native handle to take ownership of.
 * @return A connection that closes the native handle automatically.
 * @throws std::bad_alloc If the owning session cannot be allocated.
 */
DeviceHandle DeviceHandle::Adopt(
    const std::shared_ptr<void>& owner,
    libusb_device_handle* handle) {
    // Keep the native handle guarded while allocating the C++ session.
    std::unique_ptr<libusb_device_handle, decltype(&libusb_close)> guard(handle, &libusb_close);
    auto session = std::unique_ptr<Detail::Session>(new Detail::Session{owner, handle, {}});
    static_cast<void>(guard.release());
    return DeviceHandle(std::move(session));
}

namespace {

/**
 * @brief Test whether an address can select a data endpoint.
 * @param endpoint USB endpoint address including its direction bit.
 * @return True when reserved bits are clear and the endpoint number is nonzero.
 */
bool IsDataEndpoint(std::uint8_t endpoint) noexcept {
    return (endpoint & 0x70) == 0 && (endpoint & 0x0f) != 0;
}

/**
 * @brief Signature of a libusb bulk or interrupt transfer, including its calling convention.
 */
using TransferFunction = decltype(&libusb_bulk_transfer);

/**
 * @brief Validate and perform a bulk or interrupt endpoint transfer.
 * @param handle Borrowed open native handle, or null for a closed connection.
 * @param endpoint Address identifying the data endpoint.
 * @param buffer Data storage. libusb reads from it for OUT endpoints.
 * @param size Capacity or source length in bytes.
 * @param timeout Maximum time in milliseconds. Zero waits indefinitely.
 * @param read Expected direction of the transfer.
 * @param transfer Native synchronous transfer function.
 * @param operation Name for failure diagnostics, backed by static storage.
 * @return Bytes transferred, or an error including any partial progress.
 */
Result<std::size_t> TransferData(
    libusb_device_handle* handle,
    std::uint8_t endpoint,
    std::uint8_t* buffer,
    std::size_t size,
    std::chrono::milliseconds timeout,
    bool read,
    TransferFunction transfer,
    const char* operation) {
    if (!handle) {
        return Result<std::size_t>::Failure({ErrorCode::DISCONNECTED, operation});
    }
    if (!IsDataEndpoint(endpoint) || ((endpoint & LIBUSB_ENDPOINT_IN) != 0) != read ||
        !std::in_range<int>(size) || !std::in_range<unsigned int>(timeout.count())) {
        return Result<std::size_t>::Failure({ErrorCode::INVALID_ARGUMENT, operation});
    }
    int transferred = 0;
    const int code = transfer(handle, endpoint, buffer, static_cast<int>(size), &transferred,
                              static_cast<unsigned int>(timeout.count()));
    if (code < 0) {
        return Result<std::size_t>::Failure(
            Detail::MakeBackendError(code, operation, static_cast<std::size_t>(transferred)));
    }
    return Result<std::size_t>::Success(static_cast<std::size_t>(transferred));
}

/**
 * @brief Validate setup and run a control transfer in the requested direction.
 * @param handle Borrowed open native handle, or null for a closed connection.
 * @param request Host-endian USB setup fields.
 * @param buffer Data storage. libusb reads from it for OUT requests.
 * @param size Capacity or source length in bytes.
 * @param timeout Maximum time in milliseconds. Zero waits indefinitely.
 * @param read Whether the request runs from device to host.
 * @param operation Name for failure diagnostics, backed by static storage.
 * @return Bytes transferred, or an error.
 */
Result<std::size_t> TransferControl(
    libusb_device_handle* handle,
    const ControlRequest& request,
    std::uint8_t* buffer,
    std::size_t size,
    std::chrono::milliseconds timeout,
    bool read,
    const char* operation) {
    if (!handle) {
        return Result<std::size_t>::Failure({ErrorCode::DISCONNECTED, operation});
    }
    if (!std::in_range<std::uint16_t>(size) || !std::in_range<unsigned int>(timeout.count())) {
        return Result<std::size_t>::Failure({ErrorCode::INVALID_ARGUMENT, operation});
    }
    const auto requestType = static_cast<std::uint8_t>(
        (request.request_type_ & 0x7f) | (read ? LIBUSB_ENDPOINT_IN : LIBUSB_ENDPOINT_OUT));
    const int code = libusb_control_transfer(
        handle, requestType, request.request_, request.value_, request.index_, buffer,
        static_cast<std::uint16_t>(size), static_cast<unsigned int>(timeout.count()));
    if (code < 0) {
        return Result<std::size_t>::Failure(Detail::MakeBackendError(code, operation));
    }
    return Result<std::size_t>::Success(static_cast<std::size_t>(code));
}

}  // namespace

/**
 * @brief Read the active configuration value.
 * @return Configuration value, or an error. Zero means unconfigured.
 */
Result<int> DeviceHandle::GetConfiguration() const {
    constexpr auto kOperation = "Get USB configuration";
    if (!IsOpen()) {
        return Result<int>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    int configuration = 0;
    const int code = libusb_get_configuration(GetNativeHandle(), &configuration);
    if (code < 0) {
        return Result<int>::Failure(Detail::MakeBackendError(code, kOperation));
    }
    return Result<int>::Success(configuration);
}

/**
 * @brief Select or reinitialize a device configuration.
 * @param configuration Value advertised by the device. Use -1 to unconfigure.
 * @return Success or an error. Release claimed interfaces before changing the configuration.
 */
Result<void> DeviceHandle::SetConfiguration(int configuration) const {
    constexpr auto kOperation = "Set USB configuration";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (configuration < -1 || configuration > 255) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    if (session_->claimed_.any()) {
        return Result<void>::Failure({ErrorCode::BUSY, kOperation});
    }
    return Detail::MakeStatus(libusb_set_configuration(GetNativeHandle(), configuration),
                              kOperation);
}

/**
 * @brief Configure automatic kernel-driver detach and reattach.
 * @param enabled Whether claiming may disconnect and later reattach an OS driver.
 * @return Success or an error, including UNSUPPORTED on some backends.
 */
Result<void> DeviceHandle::SetAutoDetachKernelDriver(bool enabled) const {
    constexpr auto kOperation = "Set USB kernel driver auto-detach";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    return Detail::MakeStatus(libusb_set_auto_detach_kernel_driver(GetNativeHandle(), enabled),
                              kOperation);
}

/**
 * @brief Claim an interface before using its endpoints. Repeated calls for the same interface succeed.
 * @param interfaceNumber Interface number from the configuration descriptor, in 0–255.
 * @return Success or an error, such as BUSY when a driver owns the interface.
 */
Result<void> DeviceHandle::ClaimInterface(int interfaceNumber) const {
    constexpr auto kOperation = "Claim USB interface";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint8_t>(interfaceNumber)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    const int code = libusb_claim_interface(GetNativeHandle(), interfaceNumber);
    if (code == LIBUSB_SUCCESS) {
        session_->claimed_.set(static_cast<std::size_t>(interfaceNumber));
    }
    return Detail::MakeStatus(code, kOperation);
}

/**
 * @brief Release an interface early. Closing the handle also releases it.
 * @param interfaceNumber Interface number originally claimed through this handle.
 * @return Success or an error.
 */
Result<void> DeviceHandle::ReleaseInterface(int interfaceNumber) const {
    constexpr auto kOperation = "Release USB interface";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint8_t>(interfaceNumber)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    const int code = libusb_release_interface(GetNativeHandle(), interfaceNumber);
    if (code == LIBUSB_SUCCESS || code == LIBUSB_ERROR_NO_DEVICE || code == LIBUSB_ERROR_NOT_FOUND) {
        session_->claimed_.reset(static_cast<std::size_t>(interfaceNumber));
    }
    return Detail::MakeStatus(code, kOperation);
}

/**
 * @brief Select an alternate setting for a claimed interface.
 * @param interfaceNumber Interface number already claimed through this handle.
 * @param alternateSetting Alternate setting from the interface descriptor.
 * @return Success or an error.
 */
Result<void> DeviceHandle::SetAlternateSetting(int interfaceNumber, int alternateSetting) const {
    constexpr auto kOperation = "Set USB alternate setting";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint8_t>(interfaceNumber) ||
        !std::in_range<std::uint8_t>(alternateSetting)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return Detail::MakeStatus(
        libusb_set_interface_alt_setting(GetNativeHandle(), interfaceNumber, alternateSetting),
        kOperation);
}

/**
 * @brief Clear a stall and reset the endpoint data toggle.
 * @param endpoint USB endpoint address including its direction bit.
 * @return Success or an error. Cancel queued transfers before calling.
 */
Result<void> DeviceHandle::ClearHalt(std::uint8_t endpoint) const {
    constexpr auto kOperation = "Clear USB endpoint halt";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!IsDataEndpoint(endpoint)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return Detail::MakeStatus(libusb_clear_halt(GetNativeHandle(), endpoint), kOperation);
}

/**
 * @brief Reset the connected device and ask libusb to restore its state.
 * @return Success or an error. Re-enumerate if the backend reports NOT_FOUND.
 */
Result<void> DeviceHandle::Reset() const {
    constexpr auto kOperation = "Reset USB device";
    if (!IsOpen()) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    return Detail::MakeStatus(libusb_reset_device(GetNativeHandle()), kOperation);
}

/**
 * @brief Read a device string using the backend ASCII conversion.
 * @param index Nonzero string descriptor index from DeviceInfo.
 * @return The decoded string or a descriptor error.
 * @throws std::bad_alloc If the returned string cannot be allocated.
 */
Result<std::string> DeviceHandle::ReadAsciiString(std::uint8_t index) const {
    constexpr auto kOperation = "Read USB string descriptor";
    if (!IsOpen()) {
        return Result<std::string>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (index == 0) {
        return Result<std::string>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    // The string descriptor's length is one byte, including its header.
    std::array<std::uint8_t, 255> buffer{};
    const int length = libusb_get_string_descriptor_ascii(
        GetNativeHandle(), index, buffer.data(), static_cast<int>(buffer.size()));
    if (length < 0) {
        return Result<std::string>::Failure(Detail::MakeBackendError(length, kOperation));
    }
    return Result<std::string>::Success(
        std::string(reinterpret_cast<const char*>(buffer.data()), static_cast<std::size_t>(length)));
}

/**
 * @brief Receive bytes using a bulk endpoint.
 * @param endpoint USB IN endpoint address.
 * @param buffer Writable destination buffer.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return Transferred bytes, or an error with any reported partial progress.
 */
Result<std::size_t> DeviceHandle::ReadBulk(
    std::uint8_t endpoint,
    std::span<std::uint8_t> buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(GetNativeHandle(), endpoint, buffer.data(), buffer.size(), timeout, true,
                        &libusb_bulk_transfer, "Read USB bulk endpoint");
}

/**
 * @brief Send bytes using a bulk endpoint.
 * @param endpoint USB OUT endpoint address.
 * @param buffer Source buffer consumed by the device.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return Transferred bytes, or an error with any reported partial progress.
 */
Result<std::size_t> DeviceHandle::WriteBulk(
    std::uint8_t endpoint,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(GetNativeHandle(), endpoint, const_cast<std::uint8_t*>(buffer.data()),
                        buffer.size(), timeout, false, &libusb_bulk_transfer,
                        "Write USB bulk endpoint");
}

/**
 * @brief Receive bytes using a interrupt endpoint.
 * @param endpoint USB IN endpoint address.
 * @param buffer Writable destination buffer.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return Transferred bytes, or an error with any reported partial progress.
 */
Result<std::size_t> DeviceHandle::ReadInterrupt(
    std::uint8_t endpoint,
    std::span<std::uint8_t> buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(GetNativeHandle(), endpoint, buffer.data(), buffer.size(), timeout, true,
                        &libusb_interrupt_transfer, "Read USB interrupt endpoint");
}

/**
 * @brief Send bytes using a interrupt endpoint.
 * @param endpoint USB OUT endpoint address.
 * @param buffer Source buffer consumed by the device.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return Transferred bytes, or an error with any reported partial progress.
 */
Result<std::size_t> DeviceHandle::WriteInterrupt(
    std::uint8_t endpoint,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(GetNativeHandle(), endpoint, const_cast<std::uint8_t*>(buffer.data()),
                        buffer.size(), timeout, false, &libusb_interrupt_transfer,
                        "Write USB interrupt endpoint");
}

/**
 * @brief Issue a device-to-host control request.
 * @param request Control request fields in host byte order.
 * @param buffer Writable destination buffer.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return Transferred bytes, or a control transfer error.
 */
Result<std::size_t> DeviceHandle::ControlIn(
    const ControlRequest& request,
    std::span<std::uint8_t> buffer,
    std::chrono::milliseconds timeout) const {
    return TransferControl(GetNativeHandle(), request, buffer.data(), buffer.size(), timeout, true,
                           "Read USB control request");
}

/**
 * @brief Issue a host-to-device control request.
 * @param request Control request fields in host byte order.
 * @param buffer Source buffer. An empty span sends a setup-only request.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return Transferred bytes, or a control transfer error.
 */
Result<std::size_t> DeviceHandle::ControlOut(
    const ControlRequest& request,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds timeout) const {
    return TransferControl(GetNativeHandle(), request, const_cast<std::uint8_t*>(buffer.data()),
                           buffer.size(), timeout, false, "Write USB control request");
}

#else

/**
 * @brief Report that this build has no USB backend.
 * @return An UNSUPPORTED result.
 */
Result<int> DeviceHandle::GetConfiguration() const {
    return Result<int>::Failure({ErrorCode::UNSUPPORTED, "Get USB configuration"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param configuration Value advertised by the device. Use -1 to unconfigure.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::SetConfiguration([[maybe_unused]] int configuration) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Set USB configuration"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param enabled Whether claiming may disconnect and later reattach an OS driver.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::SetAutoDetachKernelDriver([[maybe_unused]] bool enabled) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Set USB kernel driver auto-detach"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param interfaceNumber Interface number from the configuration descriptor, in 0–255.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::ClaimInterface([[maybe_unused]] int interfaceNumber) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Claim USB interface"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param interfaceNumber Interface number originally claimed through this handle.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::ReleaseInterface([[maybe_unused]] int interfaceNumber) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Release USB interface"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param interfaceNumber Interface number already claimed through this handle.
 * @param alternateSetting Alternate setting from the interface descriptor.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::SetAlternateSetting(
    [[maybe_unused]] int interfaceNumber,
    [[maybe_unused]] int alternateSetting) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Set USB alternate setting"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param endpoint USB endpoint address including its direction bit.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::ClearHalt([[maybe_unused]] std::uint8_t endpoint) const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Clear USB endpoint halt"});
}

/**
 * @brief Report that this build has no USB backend.
 * @return An UNSUPPORTED result.
 */
Result<void> DeviceHandle::Reset() const {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Reset USB device"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param index Nonzero string descriptor index from DeviceInfo.
 * @return An UNSUPPORTED result.
 * @throws std::bad_alloc If the returned string cannot be allocated.
 */
Result<std::string> DeviceHandle::ReadAsciiString([[maybe_unused]] std::uint8_t index) const {
    return Result<std::string>::Failure({ErrorCode::UNSUPPORTED, "Read USB string descriptor"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param endpoint USB IN endpoint address.
 * @param buffer Writable destination buffer.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return An UNSUPPORTED result.
 */
Result<std::size_t> DeviceHandle::ReadBulk(
    [[maybe_unused]] std::uint8_t endpoint,
    [[maybe_unused]] std::span<std::uint8_t> buffer,
    [[maybe_unused]] std::chrono::milliseconds timeout) const {
    return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, "Read USB bulk endpoint"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param endpoint USB OUT endpoint address.
 * @param buffer Source buffer consumed by the device.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return An UNSUPPORTED result.
 */
Result<std::size_t> DeviceHandle::WriteBulk(
    [[maybe_unused]] std::uint8_t endpoint,
    [[maybe_unused]] std::span<const std::uint8_t> buffer,
    [[maybe_unused]] std::chrono::milliseconds timeout) const {
    return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, "Write USB bulk endpoint"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param endpoint USB IN endpoint address.
 * @param buffer Writable destination buffer.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return An UNSUPPORTED result.
 */
Result<std::size_t> DeviceHandle::ReadInterrupt(
    [[maybe_unused]] std::uint8_t endpoint,
    [[maybe_unused]] std::span<std::uint8_t> buffer,
    [[maybe_unused]] std::chrono::milliseconds timeout) const {
    return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, "Read USB interrupt endpoint"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param endpoint USB OUT endpoint address.
 * @param buffer Source buffer consumed by the device.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return An UNSUPPORTED result.
 */
Result<std::size_t> DeviceHandle::WriteInterrupt(
    [[maybe_unused]] std::uint8_t endpoint,
    [[maybe_unused]] std::span<const std::uint8_t> buffer,
    [[maybe_unused]] std::chrono::milliseconds timeout) const {
    return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, "Write USB interrupt endpoint"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param request Control request fields in host byte order.
 * @param buffer Writable destination buffer.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return An UNSUPPORTED result.
 */
Result<std::size_t> DeviceHandle::ControlIn(
    [[maybe_unused]] const ControlRequest& request,
    [[maybe_unused]] std::span<std::uint8_t> buffer,
    [[maybe_unused]] std::chrono::milliseconds timeout) const {
    return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, "Read USB control request"});
}

/**
 * @brief Report that this build has no USB backend.
 * @param request Control request fields in host byte order.
 * @param buffer Source buffer. An empty span sends a setup-only request.
 * @param timeout Maximum transfer time. Zero permits an indefinite wait.
 * @return An UNSUPPORTED result.
 */
Result<std::size_t> DeviceHandle::ControlOut(
    [[maybe_unused]] const ControlRequest& request,
    [[maybe_unused]] std::span<const std::uint8_t> buffer,
    [[maybe_unused]] std::chrono::milliseconds timeout) const {
    return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, "Write USB control request"});
}

#endif

}  // namespace XOS::Usb
