/**
 * @file connection.cc
 * @brief Implements optional USB connection operations shared between backends.
 */

#include "connection.h"
#include "descriptor.h"

#include <array>

namespace XOS::Usb::Detail {

/**
 * @brief Read the active configuration with a standard control request.
 * @return Configuration value or the device error.
 */
Result<int> Connection::GetConfiguration() {
    std::array<std::uint8_t, 1> value{};
    const auto                  read = Control({.request_type_ = 0x80, .request_ = 8}, value, 1000);
    if (!read) {
        return Result<int>::Failure(read.GetError());
    }
    if (read.GetValue() != value.size()) {
        return Result<int>::Failure({ErrorCode::IO, "Read USB configuration"});
    }
    return Result<int>::Success(value.front());
}

/**
 * @brief Report when the OS owns configuration selection.
 * @param configuration Requested value.
 * @return An unsupported operation.
 */
Result<void> Connection::SetConfiguration([[maybe_unused]] int configuration) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Set USB configuration"});
}

/**
 * @brief Report when the backend cannot change kernel-driver ownership.
 * @param enabled Requested driver detach mode.
 * @return An unsupported operation.
 */
Result<void> Connection::SetAutoDetach([[maybe_unused]] bool enabled) {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Set USB kernel driver auto-detach"});
}

/**
 * @brief Report when the backend cannot reset USB devices.
 * @return An unsupported operation.
 */
Result<void> Connection::Reset() {
    return Result<void>::Failure({ErrorCode::UNSUPPORTED, "Reset USB device"});
}

/**
 * @brief Read the configuration header and request the exact advertised payload length.
 * @param connection Open platform connection.
 * @param index Configuration descriptor index.
 * @return Owned configuration bytes or a USB error.
 * @throws std::bad_alloc If the descriptor buffer cannot be allocated.
 */
Result<std::vector<std::uint8_t>> ReadConfiguration(Connection& connection, std::uint8_t index) {
    using Bytes = Result<std::vector<std::uint8_t>>;
    constexpr Error      kMalformed{ErrorCode::IO, "Read USB configuration descriptor"};
    const ControlRequest setup{
        .request_type_ = 0x80,
        .request_      = 6,
        .value_        = static_cast<std::uint16_t>(0x0200 | index),
    };
    std::array<std::uint8_t, 9> header{};
    const auto                  first = connection.Control(setup, header, 1000);
    if (!first) {
        return Bytes::Failure(first.GetError());
    }
    const auto length = ReadLittle16(header.data() + 2);
    if (first.GetValue() != header.size() || header[0] < 9 || header[1] != 2 ||
        length < header.size()) {
        return Bytes::Failure(kMalformed);
    }
    std::vector<std::uint8_t> bytes(length);
    const auto                full = connection.Control(setup, bytes, 1000);
    if (!full) {
        return Bytes::Failure(full.GetError());
    }
    if (full.GetValue() != length) {
        return Bytes::Failure(kMalformed);
    }
    return Bytes::Success(std::move(bytes));
}

}  // namespace XOS::Usb::Detail
