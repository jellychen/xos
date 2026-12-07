/**
 * @file posix-device.h
 * @brief Wraps an unframed POSIX packet descriptor in the portable packet interface.
 */

#ifndef XOS_NET_PROXY_POSIX_DEVICE_H
#define XOS_NET_PROXY_POSIX_DEVICE_H

#include "packet-device.h"
#include "posix-descriptor.h"

#include <string>

namespace XOS::NetProxy::Detail {

/**
 * @brief Owns a nonblocking descriptor that preserves IP packet boundaries.
 */
class PosixDevice final : public PacketDevice {
public:

    /**
     * @brief Own an already nonblocking packet descriptor.
     * @param descriptor Descriptor transferred to the object.
     * @param name Device name copied for logging.
     * @param packetSocket True for a datagram or sequenced-packet socket.
     * @throws std::bad_alloc If copying the device name fails.
     */
    PosixDevice(PosixDescriptor&& descriptor, std::string_view name, bool packetSocket = false);

    /**
     * @brief Access the name assigned to this endpoint.
     * @return View valid until destruction.
     */
    [[nodiscard]] std::string_view GetName() const noexcept override;

    /**
     * @brief Read one IP packet.
     * @param buffer Output storage borrowed during the read.
     * @param deadline Monotonic I/O deadline.
     * @return Number of bytes read or a native error.
     */
    [[nodiscard]] Result<std::size_t> ReadPacket(
        std::span<std::byte> buffer,
        Common::Deadline     deadline) noexcept override;

    /**
     * @brief Write one complete IP packet.
     * @param packet Unframed IP packet borrowed during the write.
     * @param deadline Monotonic I/O deadline.
     * @return Success if the full packet was delivered, or a native error.
     */
    [[nodiscard]] Result<void> WritePacket(
        std::span<const std::byte> packet,
        Common::Deadline           deadline) noexcept override;

private:

    /**
     * @brief Owned packet-oriented descriptor.
     */
    PosixDescriptor descriptor_;

    /**
     * @brief Device name presented by GetName().
     */
    std::string name_;

    /**
     * @brief Selects datagram truncation detection and signal-safe sends for packet sockets.
     */
    bool packet_socket_;
};

}  // namespace XOS::NetProxy::Detail

#endif  // XOS_NET_PROXY_POSIX_DEVICE_H
