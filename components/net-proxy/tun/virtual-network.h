/**
 * @file virtual-network.h
 * @brief Opens and operates a packet-oriented virtual network with traffic counters.
 */

#ifndef XOS_NET_PROXY_VIRTUAL_NETWORK_H
#define XOS_NET_PROXY_VIRTUAL_NETWORK_H

#include "network-options.h"
#include "packet-device.h"
#include "traffic-stats.h"

#include <memory>

namespace XOS::NetProxy {

namespace Detail {
struct TrafficCounters;
}

/**
 * @brief Owns a virtual interface or a packet channel supplied by a host.
 * @details A reader and a writer may operate concurrently. Statistics may be sampled from
 *          any thread. Stop I/O before destroying or moving the owner.
 */
class VirtualNetwork final {
public:

    /**
     * @brief Check whether the build can open a native interface directly.
     * @return True if Open() has a backend. Runtime permission or driver checks occur at open.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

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
     * @param name Descriptive interface name copied by the device.
     * @return Owned interface or a native error. Unsupported builds leave the descriptor alone.
     * @throws std::bad_alloc If device storage cannot be allocated.
     * @details Use with Android VpnService or HarmonyOS. Datagram and supported sequenced-packet
     *          sockets can also be adopted. Reads and writes use nonblocking mode.
     */
    [[nodiscard]] static Result<VirtualNetwork> AdoptDescriptor(
        int              descriptor,
        std::string_view name);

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
     * @param buffer Borrowed buffer. Allow at least 65575 bytes to avoid truncation.
     * @param deadline Monotonic I/O deadline.
     * @return Packet size or an error. A failed read is excluded from the counters.
     */
    [[nodiscard]] Result<std::size_t> ReadPacket(
        std::span<std::byte> buffer,
        Common::Deadline     deadline) noexcept;

    /**
     * @brief Validate and deliver a complete IP packet.
     * @param packet Borrowed IPv4 or IPv6 packet.
     * @param deadline Monotonic I/O deadline.
     * @return Success or an error. A failed write is excluded from the counters.
     */
    [[nodiscard]] Result<void> WritePacket(
        std::span<const std::byte> packet,
        Common::Deadline           deadline) noexcept;

    /**
     * @brief Read lifetime packet and byte totals.
     * @return Snapshot, or zero counters on a moved-from owner.
     */
    [[nodiscard]] TrafficStats GetTrafficStats() const noexcept;

private:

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
