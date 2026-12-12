/**
 * @file virtual-network.h
 * @brief Opens and operates a packet-oriented virtual network with traffic counters.
 */

#ifndef XOS_NET_PROXY_VIRTUAL_NETWORK_H
#define XOS_NET_PROXY_VIRTUAL_NETWORK_H

#include "network-options.h"
#include "packet-device.h"
#include "traffic-stats.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>

namespace XOS::NetProxy {

namespace Detail {
struct TrafficCounters;
}

/**
 * @brief Largest supported IP packet, including the base IPv6 header.
 */
inline constexpr std::size_t kMaximumPacketSize = 65575;

/**
 * @brief Reusable caller-owned storage for one maximum-size IP packet.
 */
using PacketBuffer = std::array<std::byte, kMaximumPacketSize>;

/**
 * @brief Default per-call time limit when a packet operation is given no deadline.
 */
inline constexpr std::chrono::seconds kDefaultPacketTimeout{1};

/**
 * @brief Owns a virtual interface or a packet channel supplied by a host.
 * @details At most one read and one write may be in flight at once. Statistics may be sampled
 *          from any thread. Stop I/O before destroying or moving the owner.
 */
class VirtualNetwork final {
public:

    /**
     * @brief Check whether the build can open a native interface directly.
     * @return True if Open() has a backend. Runtime permission or driver checks occur at open.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

    /**
     * @brief Check whether a host may transfer a packet descriptor to this build.
     * @return True when AdoptDescriptor() accepts ownership, including on validation failure.
     */
    [[nodiscard]] static bool SupportsDescriptor() noexcept;

    /**
     * @brief Open a native interface with the given name, MTU and connected subnet.
     * @param options Interface configuration, borrowed for this call.
     * @return Owned interface, or a validation, permission, driver or native error.
     * @throws std::bad_alloc If native bookkeeping cannot be allocated.
     */
    [[nodiscard]] static Result<VirtualNetwork> Open(const NetworkOptions& options = {});

    /**
     * @brief Wrap an interface provided by an operating-system host or test.
     * @param device Packet device transferred into the wrapper. Null is invalid.
     * @return Owned interface or invalid_argument.
     * @throws std::bad_alloc If traffic counters cannot be allocated.
     */
    [[nodiscard]] static Result<VirtualNetwork> Adopt(std::unique_ptr<PacketDevice> device);

    /**
     * @brief Adopt an unframed POSIX TUN descriptor from an authorized host.
     * @param descriptor Owned TUN or packet socket descriptor transferred on supported targets.
     * @param name Descriptive interface name copied by the device. Defaults to "tun".
     * @return Owned interface or a native error. Unsupported builds leave the descriptor alone.
     * @throws std::bad_alloc If device storage cannot be allocated.
     * @details Use with Android VpnService or HarmonyOS. Datagram and supported sequenced-packet
     *          sockets can also be adopted. Desktop Linux checks the TUN type, attachment and
     *          absence of virtio framing. The caller must disable the packet-information header.
     *          Reads and writes use nonblocking mode.
     */
    [[nodiscard]] static Result<VirtualNetwork> AdoptDescriptor(
        int              descriptor,
        std::string_view name = "tun");

    /**
     * @brief Transfer the interface and its counters.
     * @param other Current interface owner.
     */
    VirtualNetwork(VirtualNetwork&& other) noexcept;

    /**
     * @brief Close the owned device and release counters.
     */
    ~VirtualNetwork();

    /**
     * @brief Read the device name.
     * @return Name valid until the device is destroyed, or an empty view on a moved-from owner.
     */
    [[nodiscard]] std::string_view GetName() const noexcept;

    /**
     * @brief Read one complete packet and count its size on success.
     * @param buffer Borrowed buffer. PacketBuffer accommodates every supported packet size.
     * @param deadline Monotonic I/O deadline. Defaults to one second from the call.
     * @return Packet size or an error. A failed read is excluded from the counters.
     */
    [[nodiscard]] Result<std::size_t> ReadPacket(
        std::span<std::byte> buffer,
        Common::Deadline     deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Read a packet and return a view of just the received bytes in the supplied buffer.
     * @param buffer Caller-owned storage. PacketBuffer accommodates every supported packet size.
     * @param deadline Monotonic I/O deadline. Defaults to one second from the call.
     * @return View valid until the buffer is reused or destroyed, or the read error.
     */
    [[nodiscard]] Result<std::span<const std::byte>> ReadPacketView(
        std::span<std::byte> buffer,
        Common::Deadline     deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Validate and deliver a complete IP packet.
     * @param packet Borrowed IPv4 or IPv6 packet.
     * @param deadline Monotonic I/O deadline. Defaults to one second from the call.
     * @return Success or an error. A failed write is excluded from the counters.
     */
    [[nodiscard]] Result<void> WritePacket(
        std::span<const std::byte> packet,
        Common::Deadline deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Read up to kMaximumPacketBatchSize packets without waiting to fill the batch.
     * @param slots Separate caller-owned destinations. The first batch's buffers must hold at
     *              least 20 bytes each. Use PacketBuffer for maximum-size IP packets.
     * @param deadline Monotonic deadline for the first packet. Defaults to a one-second wait.
     * @return Number of processed slots, including per-packet errors, or an error with no progress.
     * @details Only inspect slots in the returned prefix. Invalid and truncated packets report
     *          a slot error, so callers can still use other packets from that batch.
     */
    [[nodiscard]] Result<std::size_t> ReadPackets(
        std::span<PacketReadSlot> slots,
        Common::Deadline deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Validate and deliver up to kMaximumPacketBatchSize packets in order.
     * @param packets Borrowed views of complete IPv4 or IPv6 packets.
     * @param deadline Monotonic deadline for the first packet. Defaults to a one-second wait.
     * @return Confirmed prefix length and any known error. Resume from that length on retry.
     * @details If any packet in the bounded input batch is invalid, none of that batch is sent.
     */
    [[nodiscard]] PacketWriteResult WritePackets(
        std::span<const PacketView> packets,
        Common::Deadline deadline = Common::Deadline::After(kDefaultPacketTimeout)) noexcept;

    /**
     * @brief Read lifetime packet and byte totals.
     * @return Snapshot, or zero counters on a moved-from owner.
     */
    [[nodiscard]] TrafficStats GetTrafficStats() const noexcept;

private:

    friend class AsyncVirtualNetwork;

    /**
     * @brief Own a validated packet device and allocate traffic counters.
     * @param device Ownership transferred from Open() or Adopt().
     * @throws std::bad_alloc If counter storage cannot be allocated.
     */
    explicit VirtualNetwork(std::unique_ptr<PacketDevice>&& device);

    /**
     * @brief Packet channel with platform resources and a descriptive name.
     */
    std::unique_ptr<PacketDevice> device_;

    /**
     * @brief Thread-safe traffic counters which move with the device.
     */
    std::unique_ptr<Detail::TrafficCounters> counters_;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_VIRTUAL_NETWORK_H
