/**
 * @file packet-device.cc
 * @brief Provides portable batching for devices that expose single-packet I/O.
 */

#include "packet-device.h"

namespace XOS::NetProxy {
namespace {

/**
 * @brief Deadline for trying immediately available work after the first packet.
 */
constexpr Common::Deadline kNoWait(Common::Deadline::TimePoint::min());

}  // namespace

/**
 * @brief Report that the default packet device has no native readiness source.
 * @param write Direction whose source was requested.
 * @return -1 for either direction.
 */
std::intptr_t PacketDevice::GetReadinessSource(bool write) const noexcept {
    static_cast<void>(write);
    return -1;
}

/**
 * @brief Read an available prefix using the backend's single-packet operation.
 * @param slots Initialized output destinations in receive order.
 * @param deadline Maximum wait for the first packet.
 * @return Number of processed slots or the first error when no data is available.
 */
Result<std::size_t> PacketDevice::ReadPackets(
    std::span<PacketReadSlot> slots,
    Common::Deadline          deadline) noexcept {
    for (std::size_t index = 0; index < slots.size(); ++index) {
        auto&      slot = slots[index];
        const auto read = ReadPacket(slot.buffer_, index == 0 ? deadline : kNoWait);
        if (read) {
            slot.size_ = read.GetValue();
            slot.error_.clear();
            continue;
        }

        const auto error = read.GetError();
        if (error == std::errc::message_size) {
            // This packet was discarded. Record its error and keep the remaining slots usable.
            slot.size_  = 0;
            slot.error_ = error;
            continue;
        }
        if (index == 0) {
            return read;
        }
        if (error == std::errc::timed_out || error == std::errc::resource_unavailable_try_again) {
            return Result<std::size_t>::Success(index);
        }
        slot.size_  = 0;
        slot.error_ = error;
        return Result<std::size_t>::Success(index + 1);
    }
    return Result<std::size_t>::Success(slots.size());
}

/**
 * @brief Write an available prefix using the backend's single-packet operation.
 * @param packets Packet views borrowed until this call returns.
 * @param deadline Maximum wait when the first packet cannot be queued.
 * @return Known prefix length and any write error.
 */
PacketWriteResult PacketDevice::WritePackets(
    std::span<const PacketView> packets,
    Common::Deadline            deadline) noexcept {
    for (std::size_t index = 0; index < packets.size(); ++index) {
        const auto wrote = WritePacket(packets[index], index == 0 ? deadline : kNoWait);
        if (!wrote) {
            return {index, wrote.GetError()};
        }
    }
    return {packets.size(), {}};
}

}  // namespace XOS::NetProxy
