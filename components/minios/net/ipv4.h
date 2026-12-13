/**
 * @file ipv4.h
 * @brief IPv4 transport output and foreground network processing.
 */

#ifndef MINIOS_NET_IPV4_H
#define MINIOS_NET_IPV4_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Transport payload in one unfragmented Ethernet packet.
 */
constexpr size_t kIpv4Payload = 1480;

/**
 * @brief Routes one IPv4 transport packet through the NIC or the local input queue.
 * @param source Local host-order IPv4 address.
 * @param destination Remote host-order IPv4 address.
 * @param protocol IP protocol number.
 * @param payload Borrowed transport header and contents.
 * @param length Size of the transport packet.
 * @return Zero, or a negative ABI error. EAGAIN indicates that the caller can retry.
 */
[[nodiscard]] int SendIpv4(
    uint32_t       source,
    uint32_t       destination,
    uint8_t        protocol,
    const uint8_t* payload,
    size_t         length) noexcept;

/**
 * @brief Processes pending frames and transport timers.
 * @return Whether a socket operation may now make progress.
 */
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_network
[[nodiscard]] inline bool PollNetwork(unsigned = 0) noexcept {
    return false;
}
#else
[[nodiscard]] bool PollNetwork(unsigned budget = 0) noexcept;
#endif

}  // namespace XOS::MiniOS::Detail

#endif
