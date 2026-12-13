/**
 * @file ipv6.h
 * @brief A compact single-link route for fd00::2 and peers fd00::3 through fd00::ffff:ffff.
 */

#ifndef MINIOS_NET_IPV6_H
#define MINIOS_NET_IPV6_H

#include "net/endpoint.h"
#include "net/wire.h"

namespace XOS::MiniOS::Detail {

constexpr uint32_t kIpv6Host = 2;

/**
 * @brief Reject aliases outside the configured prefix before compressing an address.
 */
inline bool Ipv6AddressMatches(const uint8_t* bytes, uint32_t host) noexcept {
    return ReadBe32(bytes) == (host < kIpv6Host ? 0 : 0xfd000000u) && !ReadBe32(bytes + 4) &&
           !ReadBe32(bytes + 8) && ReadBe32(bytes + 12) == host;
}

inline void WriteIpv6Address(uint8_t* bytes, uint32_t host) noexcept {
    __builtin_memset(bytes, 0, 16);
    if (host >= kIpv6Host) {
        bytes[0] = 0xfd;
    }
    WriteBe32(bytes + 12, host);
}

/**
 * @brief Both on-link addresses contribute the same high word to the pseudo header.
 */
inline uint32_t
TransportSum(bool ipv6, uint32_t from, uint32_t to, uint16_t size, uint8_t protocol) noexcept {
    return Ipv4PseudoSum(from, to, size, protocol) + (ipv6 ? 2 * 0xfd00 : 0);
}

bool ReceiveIpv6(const uint8_t* frame, size_t length) noexcept;
int  SendIpv6(uint32_t host, uint8_t protocol, const uint8_t* data, size_t size) noexcept;
int  SendUdp6(uint16_t from, Endpoint target, const uint8_t* data, size_t size) noexcept;
}  // namespace XOS::MiniOS::Detail

#endif
