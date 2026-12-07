/**
 * @file socket.h
 * @brief Provides portable, interruptible transport for peer and tracker messages.
 */

#ifndef XOS_TORRENT_SOCKET_H
#define XOS_TORRENT_SOCKET_H

#include "peer.h"
#include "stop-signal.h"

#include <chrono>
#include <span>

namespace XOS::Torrent::Detail {

/**
 * @brief Owns a nonblocking POSIX or Winsock socket.
 */
class Socket {
public:

    /**
     * @brief Creates an empty socket owner.
     */
    Socket() = default;
    /**
     * @brief Releases the OS socket.
     */
    ~Socket();

    /**
     * @brief Transfers OS socket ownership.
     * @param other Donor socket.
     */
    Socket(Socket&& other) noexcept;
    /**
     * @brief Replaces the OS socket with an owned donor.
     * @param other Donor socket.
     * @return This socket.
     */
    Socket& operator=(Socket&& other) noexcept;

    /**
     * @brief Binds a TCP listen socket to a numeric address and optional ephemeral port.
     * @param endpoint Numeric endpoint, with an empty address for dual-stack wildcard.
     * @return Bound socket.
     */
    [[nodiscard]] static Socket Listen(const Peer& endpoint);

    /**
     * @brief Connects to a TCP or UDP endpoint before the connection deadline.
     * @param endpoint Numeric endpoint or a tracker DNS name.
     * @param stop Stops a pending connection.
     * @param datagram True to use UDP.
     * @param numeric True to skip DNS on peer addresses.
     * @return Connected socket.
     */
    [[nodiscard]] static Socket
    Connect(const Peer& endpoint, StopSignal stop, bool datagram = false, bool numeric = true);

    /**
     * @brief Accepts one pending TCP connection.
     * @param stop Stops the accept loop.
     * @return A new socket, or an empty socket after an idle interval.
     */
    [[nodiscard]] Socket Accept(StopSignal stop) const;

    /**
     * @brief Returns the endpoint port in host byte order.
     */
    [[nodiscard]] std::uint16_t Port() const;

    /**
     * @brief Returns true when this object owns an open socket.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

    /**
     * @brief Returns true when the local socket uses an IPv6 address.
     */
    [[nodiscard]] bool IsIPv6() const;

    /**
     * @brief Writes a whole frame (or one datagram) before the I/O deadline.
     * @param bytes Bytes to send.
     * @param stop Interrupts a pending write.
     */
    void Write(std::span<const char> bytes, StopSignal stop) const;

    /**
     * @brief Reads a whole TCP frame before the I/O deadline.
     * @param bytes Destination buffer.
     * @param stop Interrupts a pending read.
     */
    void Read(std::span<char> bytes, StopSignal stop) const;

    /**
     * @brief Reads available bytes or one UDP datagram.
     * @param bytes Destination buffer.
     * @param stop Interrupts a pending read.
     * @param timeout Maximum time before the read fails.
     * @return Bytes received, or zero at TCP end of stream.
     */
    [[nodiscard]] std::size_t
    ReadSome(std::span<char> bytes, StopSignal stop, std::chrono::milliseconds timeout) const;

private:

    /**
     * @brief Takes ownership of a configured OS socket.
     * @param handle Native socket represented without platform headers.
     */
    explicit Socket(std::uintptr_t handle) noexcept;

    /**
     * @brief Native descriptor or the common invalid sentinel.
     */
    std::uintptr_t handle_ = static_cast<std::uintptr_t>(-1);
};

}

#endif
