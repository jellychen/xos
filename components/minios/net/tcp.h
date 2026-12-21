/**
 * @file tcp.h
 * @brief Bounded TCP stream transport independent of user file descriptors.
 */

#ifndef MINIOS_NET_TCP_H
#define MINIOS_NET_TCP_H

#include "net/endpoint.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

struct TcpStream;

/**
 * @brief Allocates a closed stream to be bound, listened on or connected.
 * @return Owned stream reference or null on exhaustion.
 */
[[nodiscard]] TcpStream* OpenTcp(bool ipv6 = false) noexcept;

/**
 * @brief Assigns a local address and port.
 * @param stream Stream owned by the caller.
 * @param endpoint Local address with optional ephemeral port.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int BindTcp(TcpStream& stream, Endpoint endpoint) noexcept;

/**
 * @brief Sets whether a later listener may rebind this open connection's local port.
 * @param stream Socket to configure.
 * @param enabled True to enable address reuse.
 */
void SetTcpReuseAddress(TcpStream& stream, bool enabled) noexcept;

/**
 * @brief Enables passive opens and limits outstanding children.
 * @param stream Stream owned by the caller.
 * @param backlog Maximum number of pending children requested.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ListenTcp(TcpStream& stream, int backlog) noexcept;

/**
 * @brief Tests whether a TCP endpoint is currently accepting connections.
 * @param stream Live endpoint.
 * @return True only in the listening state.
 */
[[nodiscard]] bool IsTcpListener(const TcpStream& stream) noexcept;

/**
 * @brief Locates the first established child without transferring its ownership.
 * @param listener Stream in the listening state.
 * @param child Borrowed ready child on success.
 * @return Zero, EAGAIN when the queue is empty, or another negated ABI error.
 */
[[nodiscard]] int PeekTcpAccept(TcpStream& listener, TcpStream*& child) noexcept;

/**
 * @brief Detaches an accepted child from its listener.
 * @param child Ready child obtained from PeekTcpAccept().
 */
void AdoptTcp(TcpStream& child) noexcept;

/**
 * @brief Starts or resumes an active open.
 * @param stream Stream owned by the caller.
 * @param remote Remote IPv4 address and port.
 * @param nonblocking True when the caller must observe connection completion asynchronously.
 * @return Zero when connected, EINPROGRESS or EALREADY during a handshake, or another error.
 */
[[nodiscard]] int ConnectTcp(TcpStream& stream, Endpoint remote, bool nonblocking) noexcept;

/**
 * @brief Obtains the remote endpoint named by a connection.
 * @param stream Connected stream.
 * @return Host-order peer endpoint.
 */
[[nodiscard]] Endpoint GetTcpPeer(const TcpStream& stream) noexcept;

/**
 * @brief Returns the local endpoint, including an automatically assigned port.
 * @param stream Valid TCP stream.
 * @return Local IPv4 address and port.
 */
[[nodiscard]] Endpoint GetTcpLocal(const TcpStream& stream) noexcept;

/**
 * @brief Reports whether a connection has a peer address to expose via getpeername.
 * @param stream Valid TCP stream.
 * @return True after the handshake and before the terminal state.
 */
[[nodiscard]] bool HasTcpPeer(const TcpStream& stream) noexcept;

/**
 * @brief Reports the pending transport error without consuming it.
 * @param stream Valid TCP stream.
 * @return Positive errno value, or zero.
 */
[[nodiscard]] int PendingTcpError(const TcpStream& stream) noexcept;

/**
 * @brief Consumes a pending error after successfully returning it to the caller.
 * @param stream Valid TCP stream.
 */
void ClearTcpError(TcpStream& stream) noexcept;

/**
 * @brief Reads the current SO_REUSEADDR setting.
 * @param stream Valid TCP stream.
 * @return True if reuse has been requested.
 */
[[nodiscard]] bool TcpReuseAddress(const TcpStream& stream) noexcept;

/**
 * @brief Checks how many bytes can be staged for sending.
 * @param stream Connected stream.
 * @param requested Requested byte count.
 * @return Size accepted now, or a negated ABI error.
 */
[[nodiscard]] int TcpSendSpace(TcpStream& stream, size_t requested) noexcept;

/**
 * @brief Copies and transmits bytes validated by TcpSendSpace().
 * @param stream Connected stream.
 * @param bytes Borrowed payload.
 * @param size Size admitted by TcpSendSpace().
 */
void WriteTcp(TcpStream& stream, const uint8_t* bytes, size_t size) noexcept;

/**
 * @brief Checks how many bytes can be received now.
 * @param stream Connected stream.
 * @param requested Destination capacity.
 * @return Readable bytes, EOF, or a negated ABI error.
 */
[[nodiscard]] int TcpReceiveSize(const TcpStream& stream, size_t requested) noexcept;

/**
 * @brief Copies bytes validated by TcpReceiveSize() without consuming them.
 * @param stream Connected stream.
 * @param bytes Destination for size bytes.
 * @param size Count admitted by TcpReceiveSize().
 */
void PeekTcp(const TcpStream& stream, uint8_t* bytes, size_t size) noexcept;
void ConsumeTcp(TcpStream& stream, size_t size) noexcept;

/**
 * @brief Ends reception, sending, or both directions of a connection.
 * @param stream Connected stream.
 * @param how POSIX SHUT_RD, SHUT_WR or SHUT_RDWR.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int ShutdownTcp(TcpStream& stream, unsigned how) noexcept;

/**
 * @brief Drops application ownership, completing the TCP close in the transport.
 * @param stream Owned stream to close.
 */
void CloseTcp(TcpStream& stream) noexcept;

/**
 * @brief Handles one received IPv4 TCP packet.
 * @param source Source IPv4 address.
 * @param destination Destination IPv4 address.
 * @param packet Borrowed transport bytes.
 * @param size TCP wire size in bytes.
 */
void ReceiveTcp(
    uint32_t       source,
    uint32_t       destination,
    const uint8_t* packet,
    size_t         size,
    bool           ipv6 = false) noexcept;

/**
 * @brief Processes timers and reports whether socket operations can make progress.
 * @param next Earliest remaining TCP deadline, or zero when idle.
 * @return True when data, connection or send readiness changed.
 */
[[nodiscard]] bool PollTcp(uint64_t& next) noexcept;

/**
 * @brief Inspects a connected or listening stream without consuming bytes or a child.
 * @param stream Stream to inspect.
 * @param requested Requested readiness bits.
 * @return Available I/O, peer shutdown and error events.
 */
[[nodiscard]] uint16_t TcpEvents(TcpStream& stream, uint16_t requested) noexcept;

/**
 * @brief Whether there may be TCP work or pending wakeups.
 */
[[nodiscard]] bool HasTcpWork() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
