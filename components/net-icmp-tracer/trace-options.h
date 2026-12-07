/**
 * @file trace-options.h
 * @brief Configures an ICMP route trace.
 */

#ifndef XOS_NET_ICMP_TRACER_TRACE_OPTIONS_H
#define XOS_NET_ICMP_TRACER_TRACE_OPTIONS_H

#include <chrono>

namespace XOS::NetIcmpTracer {

/**
 * @brief Selects the IP protocol for the probes and destination lookup.
 */
enum class AddressFamily {
    /**
     * @brief Use the resolver's address order.
     */
    ANY,

    /**
     * @brief Use IPv4 and ICMP Echo.
     */
    IPV4,

    /**
     * @brief Use IPv6 and ICMPv6 Echo.
     */
    IPV6,
};

/**
 * @brief Controls the bounds and address family of a trace.
 */
struct TraceOptions {
    /**
     * @brief Largest IPv4 TTL or IPv6 Hop Limit to probe, in [1, 255].
     */
    int max_hops_ = 30;

    /**
     * @brief Reply deadline per probe, in milliseconds, in [1, 60000].
     */
    std::chrono::milliseconds timeout_{1000};

    /**
     * @brief Address family to use for this trace.
     */
    AddressFamily family_ = AddressFamily::ANY;
};

}  // namespace XOS::NetIcmpTracer

#endif  // XOS_NET_ICMP_TRACER_TRACE_OPTIONS_H
