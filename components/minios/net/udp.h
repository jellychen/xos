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

struct Process;

/*
 * Ordinary Ethernet maximum UDP payload.
 */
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
    size_t         length,
    bool           ipv6 = false) noexcept;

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

/**
 * @brief Sends a packet from the kernel DHCP client before or after configuration.
 * @param source Client IPv4 address, zero before acquisition.
 * @param destination DHCP server or link broadcast.
 * @param payload Borrowed BOOTP message.
 * @param length Byte length of the message.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int SendDhcpPacket(
    uint32_t       source,
    uint32_t       destination,
    const uint8_t* payload,
    size_t         length) noexcept;

/**
 * @brief Routes a committed file slice through a shared block and NIC DMA slot.
 * @param process File owner.
 * @param source Bound or wildcard local endpoint.
 * @param destination External peer.
 * @param fd Readable input descriptor.
 * @param offset Explicit file position.
 * @param length Number of application bytes.
 * @return Queued payload length or negative error.
 */
[[nodiscard]] int SendFileDatagram(
    Process& process,
    Endpoint source,
    Endpoint destination,
    uint64_t fd,
    uint64_t offset,
    unsigned length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
