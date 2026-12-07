/**
 * @file device-handle.cc
 * @brief Validates USB requests before passing the caller's buffers to the OS.
 */

#include "device-handle.h"

#include "backend/connection.h"
#include "backend/endpoint-address.h"

#include <utility>

namespace XOS::Usb {
namespace {

/**
 * @brief Validate and run a data transfer without copying the caller's buffer.
 * @param connection Borrowed connection or null for a closed handle.
 * @param endpoint USB address.
 * @param buffer Borrowed transfer buffer.
 * @param timeout Caller wait limit.
 * @param input Whether the caller expects an IN endpoint.
 * @param type Bulk or interrupt transfer type.
 * @return Actual transfer count or an error.
 */
Result<std::size_t> TransferData(
    Detail::Connection*       connection,
    std::uint8_t              endpoint,
    std::span<std::uint8_t>   buffer,
    std::chrono::milliseconds timeout,
    bool                      input,
    TransferType              type) {
    constexpr auto kOperation = "Transfer USB endpoint data";
    if (!connection) {
        return Result<std::size_t>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!Detail::IsDataEndpoint(endpoint) || ((endpoint & 0x80) != 0) != input ||
        !std::in_range<int>(buffer.size()) || !std::in_range<unsigned int>(timeout.count())) {
        return Result<std::size_t>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    if (type != TransferType::BULK && type != TransferType::INTERRUPT) {
        return Result<std::size_t>::Failure({ErrorCode::UNSUPPORTED, kOperation});
    }
    return connection->Transfer(type, endpoint, buffer, static_cast<unsigned int>(timeout.count()));
}

/**
 * @brief Set the intended control direction and validate the setup transfer limits.
 * @param connection Borrowed connection or null for a closed handle.
 * @param request Setup fields.
 * @param buffer Borrowed control data.
 * @param timeout Caller wait limit.
 * @param input Whether the device writes into the buffer.
 * @return Length transferred or an error.
 */
Result<std::size_t> TransferControl(
    Detail::Connection*       connection,
    ControlRequest            request,
    std::span<std::uint8_t>   buffer,
    std::chrono::milliseconds timeout,
    bool                      input) {
    constexpr auto kOperation = "Transfer USB control request";
    if (!connection) {
        return Result<std::size_t>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint16_t>(buffer.size()) ||
        !std::in_range<unsigned int>(timeout.count())) {
        return Result<std::size_t>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    request.request_type_ =
        static_cast<std::uint8_t>((request.request_type_ & 0x7f) | (input ? 0x80 : 0));
    return connection->Control(request, buffer, static_cast<unsigned int>(timeout.count()));
}

/**
 * @brief Adapt const output storage to the OS interfaces' shared IN/OUT buffer ABI.
 * @param buffer Source storage that the backend may only read.
 * @return The same bytes, borrowed for the duration of a write.
 */
std::span<std::uint8_t> BorrowOutput(std::span<const std::uint8_t> buffer) noexcept {
    return {const_cast<std::uint8_t*>(buffer.data()), buffer.size()};
}

}  // namespace

/**
 * @brief Adopt a fully opened connection.
 * @param connection Owning platform connection.
 */
DeviceHandle::DeviceHandle(std::unique_ptr<Detail::Connection>&& connection) noexcept
    : connection_(std::move(connection)) {
}

/**
 * @brief Release the connection and claimed interfaces.
 */
DeviceHandle::~DeviceHandle() = default;

/**
 * @brief Move ownership of an open connection.
 * @param other Connection to move from.
 */
DeviceHandle::DeviceHandle(DeviceHandle&& other) noexcept = default;

/**
 * @brief Replace this connection with another.
 * @param other Connection to move from.
 * @return This object.
 */
DeviceHandle& DeviceHandle::operator=(DeviceHandle&& other) noexcept = default;

/**
 * @brief Check whether the object currently owns a connection.
 * @return True for an open connection.
 */
bool DeviceHandle::IsOpen() const noexcept {
    return static_cast<bool>(connection_);
}

/**
 * @brief Release the connection before this wrapper leaves scope.
 */
void DeviceHandle::Close() noexcept {
    connection_.reset();
}

/**
 * @brief Read the active USB configuration.
 * @return Operation result or a typed USB error.
 */
Result<int> DeviceHandle::GetConfiguration() const {
    constexpr auto kOperation = "Read USB configuration";
    if (!connection_) {
        return Result<int>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    return connection_->GetConfiguration();
}

/**
 * @brief Change the active USB configuration.
 * @param configuration Configuration value or -1 to unconfigure.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::SetConfiguration(int configuration) const {
    constexpr auto kOperation = "Set USB configuration";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (configuration < -1 || configuration > 255) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return connection_->SetConfiguration(configuration);
}

/**
 * @brief Set driver detach behavior for this connection.
 * @param enabled Whether to allow driver detachment.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::SetAutoDetachKernelDriver(bool enabled) const {
    constexpr auto kOperation = "Set USB kernel driver auto-detach";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    return connection_->SetAutoDetach(enabled);
}

/**
 * @brief Claim the requested USB interface.
 * @param interfaceNumber USB interface number.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::ClaimInterface(int interfaceNumber) const {
    constexpr auto kOperation = "Claim USB interface";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint8_t>(interfaceNumber)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return connection_->Claim(static_cast<std::uint8_t>(interfaceNumber));
}

/**
 * @brief Give up a claimed USB interface.
 * @param interfaceNumber USB interface number.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::ReleaseInterface(int interfaceNumber) const {
    constexpr auto kOperation = "Release USB interface";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint8_t>(interfaceNumber)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return connection_->Release(static_cast<std::uint8_t>(interfaceNumber));
}

/**
 * @brief Select an alternate setting on a claimed interface.
 * @param interfaceNumber USB interface number.
 * @param alternateSetting USB alternate setting.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::SetAlternateSetting(int interfaceNumber, int alternateSetting) const {
    constexpr auto kOperation = "Set USB alternate setting";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!std::in_range<std::uint8_t>(interfaceNumber) ||
        !std::in_range<std::uint8_t>(alternateSetting)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return connection_->SetAlternate(
        static_cast<std::uint8_t>(interfaceNumber), static_cast<std::uint8_t>(alternateSetting));
}

/**
 * @brief Clear a stalled data endpoint.
 * @param endpoint USB endpoint address.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::ClearHalt(std::uint8_t endpoint) const {
    constexpr auto kOperation = "Clear USB endpoint halt";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (!Detail::IsDataEndpoint(endpoint)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }
    return connection_->ClearHalt(endpoint);
}

/**
 * @brief Reset the device through the OS.
 * @return Operation result or a typed USB error.
 */
Result<void> DeviceHandle::Reset() const {
    constexpr auto kOperation = "Reset USB device";
    if (!connection_) {
        return Result<void>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    return connection_->Reset();
}

/**
 * @brief Read through a USB bulk data endpoint.
 * @param endpoint USB data endpoint.
 * @param buffer Destination buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::ReadBulk(
    std::uint8_t              endpoint,
    std::span<std::uint8_t>   buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(connection_.get(), endpoint, buffer, timeout, true, TransferType::BULK);
}

/**
 * @brief Read through a USB interrupt data endpoint.
 * @param endpoint USB data endpoint.
 * @param buffer Destination buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::ReadInterrupt(
    std::uint8_t              endpoint,
    std::span<std::uint8_t>   buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(
        connection_.get(), endpoint, buffer, timeout, true, TransferType::INTERRUPT);
}

/**
 * @brief Read through a USB data endpoint.
 * @param endpoint USB data endpoint.
 * @param buffer Destination buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::Read(
    const Endpoint&           endpoint,
    std::span<std::uint8_t>   buffer,
    std::chrono::milliseconds timeout) const {
    return TransferData(
        connection_.get(), endpoint.address_, buffer, timeout, true, endpoint.type_);
}

/**
 * @brief Read a device control response.
 * @param request USB setup fields.
 * @param buffer Destination buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::ControlIn(
    const ControlRequest&     request,
    std::span<std::uint8_t>   buffer,
    std::chrono::milliseconds timeout) const {
    return TransferControl(connection_.get(), request, buffer, timeout, true);
}

/**
 * @brief Write through a USB bulk data endpoint.
 * @param endpoint USB data endpoint.
 * @param buffer Source buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::WriteBulk(
    std::uint8_t                  endpoint,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds     timeout) const {
    return TransferData(
        connection_.get(), endpoint, BorrowOutput(buffer), timeout, false, TransferType::BULK);
}

/**
 * @brief Write through a USB interrupt data endpoint.
 * @param endpoint USB data endpoint.
 * @param buffer Source buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::WriteInterrupt(
    std::uint8_t                  endpoint,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds     timeout) const {
    return TransferData(
        connection_.get(), endpoint, BorrowOutput(buffer), timeout, false, TransferType::INTERRUPT);
}

/**
 * @brief Write through a USB data endpoint.
 * @param endpoint USB data endpoint.
 * @param buffer Source buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::Write(
    const Endpoint&               endpoint,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds     timeout) const {
    return TransferData(
        connection_.get(), endpoint.address_, BorrowOutput(buffer), timeout, false, endpoint.type_);
}

/**
 * @brief Send a control request to the device.
 * @param request USB setup fields.
 * @param buffer Source buffer.
 * @param timeout Wait limit in milliseconds.
 * @return Operation result or a typed USB error.
 */
Result<std::size_t> DeviceHandle::ControlOut(
    const ControlRequest&         request,
    std::span<const std::uint8_t> buffer,
    std::chrono::milliseconds     timeout) const {
    return TransferControl(connection_.get(), request, BorrowOutput(buffer), timeout, false);
}

}  // namespace XOS::Usb
