/**
 * @file options.h
 * @brief Configures an ICMP or TCP network diagnostic.
 */

#ifndef XOS_LINK_PROBE_OPTIONS_H
#define XOS_LINK_PROBE_OPTIONS_H

#include <chrono>
#include <cstdint>

namespace XOS::LinkProbe {

/**
 * @brief Selects the operation and what constitutes a successful probe.
 */
enum class Mode {
    /**
     * @brief Measure ICMP Echo reachability with the system hop limit.
     */
    PING,
    /**
     * @brief Discover IP hops by increasing the ICMP probe's hop limit.
     */
    TRACE,
    /**
     * @brief Measure the time required to open a TCP connection to one port.
     */
    TCP_CONNECT,
};

/**
 * @brief Restricts the destination address selected by the system resolver.
 */
enum class AddressFamily {
    /**
     * @brief Use the first unicast address in system resolver order.
     */
    ANY,
    /**
     * @brief Use an IPv4 address.
     */
    IPV4,
    /**
     * @brief Use an IPv6 address.
     */
    IPV6,
};

/**
 * @brief Sets the bounds for a diagnostic. Defaults to three ICMP Echo probes.
 */
struct Options {
    /**
     * @brief Operation to perform.
     */
    Mode mode_ = Mode::PING;
    /**
     * @brief Address family to resolve.
     */
    AddressFamily family_ = AddressFamily::ANY;
    /**
     * @brief Probes per hop or direct destination, in [1, 255].
     */
    int count_ = 3;
    /**
     * @brief First TTL or Hop Limit in trace mode, in [1, 255].
     */
    int first_hop_ = 1;
    /**
     * @brief Last TTL or Hop Limit in trace mode, in [first_hop_, 255].
     */
    int max_hops_ = 30;
    /**
     * @brief Per-probe reply deadline, in [1, 60000] milliseconds.
     */
    std::chrono::milliseconds timeout_{1000};
    /**
     * @brief Remote service port for TCP connect mode, in [1, 65535].
     */
    std::uint16_t port_ = 443;
    /** @brief Accept only IP literals, including scoped IPv6 addresses. */
    bool numeric_only_ = false;
};

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_OPTIONS_H
