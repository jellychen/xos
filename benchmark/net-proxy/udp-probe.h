/**
 * @file udp-probe.h
 * @brief Shares a bounded IPv4 packet round trip between native network acceptance programs.
 */

#ifndef XOS_BENCHMARK_NET_PROXY_UDP_PROBE_H
#define XOS_BENCHMARK_NET_PROXY_UDP_PROBE_H

#include <net-proxy/net-proxy.h>

namespace XOS::NetProxy::Benchmark {

/**
 * @brief Test subnet address assigned to the virtual interface, within a documentation prefix.
 */
constexpr char kLocalAddress[] = "198.51.100.29";

/**
 * @brief Peer address routed to the test interface only.
 */
constexpr char kPeerAddress[] = "198.51.100.30";

/**
 * @brief UDP port used by the isolated packet round trip.
 */
constexpr std::uint16_t kPeerPort = 5051;

/**
 * @brief Reflect one expected probe packet and verify traffic accounting.
 * @param network Open virtual interface owned by the test provider.
 * @param deadline Last time at which to wait for the probe.
 * @return Success, an I/O error, or a protocol error for incorrect accounting.
 */
[[nodiscard]] Result<void> ReflectUdpProbe(
    AsyncVirtualNetwork& network,
    Common::Deadline     deadline) noexcept;

/**
 * @brief Send a UDP probe through a live virtual interface and receive its injected reply.
 * @param network Interface with kLocalAddress and an on-link route to kPeerAddress.
 * @param deadline Deadline for binding and reflecting the probe.
 * @return Successful verified exchange or a native or packet error.
 */
[[nodiscard]] Result<void> RunUdpProbe(
    AsyncVirtualNetwork& network,
    Common::Deadline     deadline) noexcept;

}  // namespace XOS::NetProxy::Benchmark

#endif  // XOS_BENCHMARK_NET_PROXY_UDP_PROBE_H
