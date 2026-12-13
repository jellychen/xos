/**
 * @file endpoint.h
 * @brief Host-order IPv4 address and transport port.
 */

#ifndef MINIOS_NET_ENDPOINT_H
#define MINIOS_NET_ENDPOINT_H

#include "net/ipv4-config.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * Independently available local route.
 */
constexpr uint32_t kLoopbackIpv4 = 0x7f000001;

/**
 * @brief Transport endpoint in host byte order.
 */
struct Endpoint {
    /**
     * @brief IPv4 address, or zero for a wildcard local bind.
     */
    uint32_t address_;

    /**
     * @brief TCP or UDP port.
     */
    uint16_t port_;

    /**
     * @brief IPv6 uses a checked on-link prefix and the host part in address_.
     */
    bool ipv6_ = false;
};

/**
 * @brief Tests whether an address can be bound on this system.
 * @param address Host-order IPv4 address.
 * @return True for a wildcard, the configured NIC address or the local route.
 */
[[nodiscard]] inline bool IsBindable(uint32_t address) noexcept {
    return address == 0 || address == GetIpv4Config().address_ || address == kLoopbackIpv4;
}

/**
 * @brief Compares the address and port of two endpoints.
 * @param left First endpoint.
 * @param right Second endpoint.
 * @return True when both fields match.
 */
[[nodiscard]] inline bool SameEndpoint(Endpoint left, Endpoint right) noexcept {
    return left.ipv6_ == right.ipv6_ && left.address_ == right.address_ &&
           left.port_ == right.port_;
}

}  // namespace XOS::MiniOS::Detail

#endif
