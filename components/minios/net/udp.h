/**
 * @file udp.h
 * @brief Interface between datagram sockets and the packet stack.
 */

#ifndef MINIOS_NET_UDP_H
#define MINIOS_NET_UDP_H

#include "net/endpoint.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

// Ordinary Ethernet maximum UDP payload.
constexpr size_t kUdpPayload = 1472;

/**
 * @brief Queues a validated UDP payload on a bound local socket.
 * @param source Origin endpoint.
 * @param destination Destination endpoint.
 * @param payload Borrowed payload.
 * @param length Payload byte length.
 * @return True if the receiving socket had room.
 */
[[nodiscard]] bool DeliverDatagram(
    Endpoint       source,
    Endpoint       destination,
    const uint8_t* payload,
    size_t         length) noexcept;

/**
 * @brief Routes a datagram through loopback or the Ethernet device.
 * @param source Bound local endpoint. A wildcard chooses the interface source address.
 * @param destination Remote endpoint.
 * @param payload Borrowed payload.
 * @param length Payload byte length.
 * @return Payload size or negated ABI error, including EAGAIN for unresolved ARP.
 */
[[nodiscard]] int
SendDatagram(Endpoint source, Endpoint destination, const uint8_t* payload, size_t length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
