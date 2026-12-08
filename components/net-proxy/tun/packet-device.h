/**
 * @file packet-device.h
 * @brief Defines a packet endpoint supplied by a native backend or an application host.
 */

#ifndef XOS_NET_PROXY_PACKET_DEVICE_H
#define XOS_NET_PROXY_PACKET_DEVICE_H

#include "../result.h"
#include "packet-read-slot.h"
#include "packet-write-result.h"

#include <common/time/deadline.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::NetProxy {

/**
 * @brief Owns a native or host-provided channel for complete IPv4 and IPv6 packets.
 * @details A single reader and a single writer may operate concurrently. The owner waits for
 *          them before closing the device. The destructor releases the underlying resources.
 */
class PacketDevice {
public:

    /**
     * @brief Return a borrowed native readiness source for the selected direction.
     * @param write Select write readiness instead of read readiness.
     * @return POSIX descriptor or Windows event as an integer, or -1 when unavailable.
     * @details Opt-in devices must honor expired deadlines without blocking and keep their
     *          readiness source valid until destruction. Windows send backpressure is reported
     *          immediately when a device has no writable event.
     */
    [[nodiscard]] virtual std::intptr_t GetReadinessSource(bool write) const noexcept;

    /**
     * @brief Release resources owned by a concrete packet device.
     */
    virtual ~PacketDevice() = default;

    /**
     * @brief Get a stable name for logs and native interface lookups.
     * @return View valid while the device lives.
     */
    [[nodiscard]] virtual std::string_view GetName() const noexcept = 0;

    /**
     * @brief Read one complete packet from the system.
     * @param buffer Borrowed destination for the duration of the call.
     * @param deadline Monotonic deadline. Try a nonblocking read on an expired deadline.
     * @return Packet size or an error such as timed_out or message_size.
     */
    [[nodiscard]] virtual Result<std::size_t> ReadPacket(
        std::span<std::byte> buffer,
        Common::Deadline     deadline) noexcept = 0;

    /**
     * @brief Deliver one complete packet to the system.
     * @param packet Borrowed IP packet valid for the duration of the call.
     * @param deadline Monotonic deadline. Try a nonblocking write on an expired deadline.
     * @return Success when the complete packet was accepted, or an error.
     */
    [[nodiscard]] virtual Result<void> WritePacket(
        std::span<const std::byte> packet,
        Common::Deadline           deadline) noexcept = 0;

    /**
     * @brief Wait for the first packet, then drain immediately available packets.
     * @param slots At most kMaximumPacketBatchSize initialized packet destinations.
     * @param deadline Monotonic deadline for the first packet.
     * @return Number of processed slots, including per-slot errors, or an error with no progress.
     * @details The default uses ReadPacket(). Set size_ and error_ for every processed slot.
     */
    [[nodiscard]] virtual Result<std::size_t> ReadPackets(
        std::span<PacketReadSlot> slots,
        Common::Deadline          deadline) noexcept;

    /**
     * @brief Deliver a prefix of the supplied complete packets in order.
     * @param packets At most kMaximumPacketBatchSize validated packet views.
     * @param deadline Monotonic deadline to wait when no progress has been made.
     * @return Number of confirmed writes and the error, if known.
     * @details The default uses WritePacket(). Once progress is made, avoid waiting for space.
     */
    [[nodiscard]] virtual PacketWriteResult WritePackets(
        std::span<const PacketView> packets,
        Common::Deadline            deadline) noexcept;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_PACKET_DEVICE_H
