/**
 * @file ipv4-config.h
 * @brief Current IPv4 lease and its read-only network configuration files.
 */

#ifndef MINIOS_NET_IPV4_CONFIG_H
#define MINIOS_NET_IPV4_CONFIG_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Configuration committed by the DHCP client, in host byte order.
 */
struct Ipv4Config {
    /**
     * @brief Configured address, or zero before a lease is available.
     */
    uint32_t address_;

    /**
     * @brief Contiguous subnet mask.
     */
    uint32_t mask_;

    /**
     * @brief Default router, or zero when the lease does not provide one.
     */
    uint32_t router_;

    /**
     * @brief Up to two DNS servers in preference order, padded with zeros.
     */
    uint32_t dns_[2];
};

/**
 * @brief Obtains the currently installed configuration.
 * @return Stable reference, updated only by foreground network processing.
 */
[[nodiscard]] const Ipv4Config& GetIpv4Config() noexcept;

/**
 * @brief Publishes a lease or clears it, updating the generated text files.
 * @param config Negotiated configuration, or an empty configuration on lease loss.
 */
void SetIpv4Config(const Ipv4Config& config) noexcept;

/**
 * @brief Obtains the live contents of a generated network file.
 * @param resolver True for resolv.conf, false for the interface report.
 * @param size Receives logical contents length without the trailing NUL.
 * @return Borrowed immutable bytes until the next configuration change.
 */
[[nodiscard]] const uint8_t* GetNetworkFile(bool resolver, size_t& size) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
