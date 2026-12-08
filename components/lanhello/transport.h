/**
 * @file transport.h
 * @brief Nonblocking multicast DNS socket transport.
 */

#ifndef XOS_LANHELLO_TRANSPORT_H
#define XOS_LANHELLO_TRANSPORT_H

#include "interface.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <mswsock.h>
#endif

namespace XOS::LanHello::Detail {

#ifdef _WIN32
using SocketHandle                           = SOCKET;
inline constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle                           = int;
inline constexpr SocketHandle kInvalidSocket = -1;
#endif

/**
 * @brief Owns one nonblocking UDP socket and its joined multicast links.
 */
class Transport final {
public:

    /**
     * @brief Open multicast DNS on every usable family and interface.
     * @param interfaces Address inventory to join.
     * @return Active sockets with their joined links.
     * @throws std::system_error If no socket can join a link.
     */
    [[nodiscard]] static std::vector<Transport> Open(const std::vector<Interface>& interfaces);

    /**
     * @brief Wait for readable sockets and process at most one packet from each.
     * @param sockets Active sockets to poll.
     * @param wait Maximum delay in milliseconds.
     * @param receive Handler receiving wire bytes, local IPv6 scope and source address bytes.
     * @throws std::system_error If polling fails.
     */
    static void Receive(
        std::span<Transport>                                                     sockets,
        std::chrono::milliseconds                                                wait,
        const std::function<void(std::string_view, unsigned, std::string_view)>& receive);

    /**
     * @brief Move ownership of the socket out of another transport.
     * @param other Transport to empty.
     */
    Transport(Transport&& other) noexcept;

    /**
     * @brief Close the socket, releasing its multicast memberships.
     */
    ~Transport();

    /**
     * @brief Borrow the links joined by this socket.
     * @return Interfaces valid while the transport remains alive and unmoved.
     */
    [[nodiscard]] const std::vector<Interface>& Interfaces() const noexcept;

    /**
     * @brief Send a packet to the mDNS group on a specific joined link.
     * @param link Interface belonging to this transport.
     * @param packet Wire bytes borrowed during the call.
     * @return Zero on success or a platform socket error.
     */
    [[nodiscard]] std::error_code Send(const Interface& link, std::string_view packet)
        const noexcept;

private:

    /**
     * @brief Open a socket for the specified address family.
     * @param family AF_INET or AF_INET6.
     * @throws std::system_error If the socket cannot be opened and configured.
     */
    explicit Transport(int family);

    /**
     * @brief Join the group and retain the interface if the kernel accepts it.
     * @param link Interface to join.
     * @return Zero on success or a platform socket error.
     */
    [[nodiscard]] std::error_code Join(const Interface& link);

    /**
     * @brief Read a datagram and obtain the ingress IPv6 scope when available.
     * @param buffer Storage for UDP payload bytes.
     * @param source Output sender address.
     * @param scope Output interface index, or zero if the kernel returned none.
     * @return Datagram byte count, or a negative value on socket failure.
     */
    [[nodiscard]] std::ptrdiff_t
    ReadDatagram(std::span<char> buffer, sockaddr_storage& source, unsigned& scope) const noexcept;

    /**
     * @brief Platform socket handle, with an invalid state after move.
     */
    SocketHandle handle_ = kInvalidSocket;

#ifdef _WIN32
    /**
     * @brief Provider function for IPv6 ancillary data, or null when unavailable.
     */
    LPFN_WSARECVMSG receive_message_ = nullptr;
#else
    /**
     * @brief Whether this socket supplies the ingress interface through IPv6 packet information.
     */
    bool packet_info_ = false;
#endif

    /**
     * @brief Interfaces joined on this socket.
     */
    std::vector<Interface> interfaces_;
};

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_TRANSPORT_H
