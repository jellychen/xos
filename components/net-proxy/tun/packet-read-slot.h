/**
 * @file packet-read-slot.h
 * @brief Describes caller storage and the outcome of one read within a packet batch.
 */

#ifndef XOS_NET_PROXY_PACKET_READ_SLOT_H
#define XOS_NET_PROXY_PACKET_READ_SLOT_H

#include <cstddef>
#include <span>
#include <system_error>

namespace XOS::NetProxy {

/**
 * @brief Read-only view of one IP packet.
 */
using PacketView = std::span<const std::byte>;

/**
 * @brief Maximum number of packets processed by one batch operation.
 */
inline constexpr std::size_t kMaximumPacketBatchSize = 64;

/**
 * @brief Borrows storage for one packet and exposes its outcome after a batch read.
 */
struct PacketReadSlot {
    /**
     * @brief Caller-owned destination. Supply separate storage for each slot.
     */
    std::span<std::byte> buffer_{};

    /**
     * @brief Valid packet size in bytes after a successful read.
     */
    std::size_t size_ = 0;

    /**
     * @brief Error for this slot, including truncation or an invalid IP header.
     */
    std::error_code error_{};

    /**
     * @brief Get the received bytes without copying.
     * @return View into the borrowed storage, or an empty view if the slot has no valid packet.
     */
    [[nodiscard]] PacketView GetPacket() const noexcept {
        return size_ <= buffer_.size() && !error_ ? buffer_.first(size_) : PacketView{};
    }
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_PACKET_READ_SLOT_H
