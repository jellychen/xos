/**
 * @file dhcp.h
 * @brief Foreground DHCPv4 lease acquisition and renewal.
 */

#ifndef MINIOS_NET_DHCP_H
#define MINIOS_NET_DHCP_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * DHCP client/server UDP port assignments and all-hosts link broadcast.
 */
constexpr uint16_t kDhcpClientPort = 68;
constexpr uint16_t kDhcpServerPort = 67;
constexpr uint32_t kIpv4Broadcast  = 0xffffffff;

/**
 * @brief Runs due DHCP work when a VirtIO interface exists.
 * @return Next absolute network counter deadline, or zero with no pending work.
 */
[[nodiscard]] uint64_t PollDhcp() noexcept;

/**
 * @brief Accepts a validated UDP payload from the DHCP server port.
 * @param destination IPv4 destination in host byte order.
 * @param bytes Borrowed BOOTP message.
 * @param length Payload length in bytes.
 */
void ReceiveDhcp(uint32_t destination, const uint8_t* bytes, size_t length) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
