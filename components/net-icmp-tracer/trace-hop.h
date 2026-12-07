/**
 * @file trace-hop.h
 * @brief Describes the result of probing one hop.
 */

#ifndef XOS_NET_ICMP_TRACER_TRACE_HOP_H
#define XOS_NET_ICMP_TRACER_TRACE_HOP_H

#include <chrono>
#include <string>

namespace XOS::NetIcmpTracer {

/**
 * @brief Classifies the reply to an ICMP probe.
 */
enum class HopStatus {
    /**
     * @brief No matching reply arrived before the deadline.
     */
    TIMEOUT,

    /**
     * @brief A router reported that the TTL or Hop Limit expired in transit.
     */
    TIME_EXCEEDED,

    /**
     * @brief The destination sent an Echo Reply.
     */
    ECHO_REPLY,

    /**
     * @brief A node reported that the destination is unreachable.
     */
    UNREACHABLE,
};

/**
 * @brief Records the reply at one TTL or Hop Limit, in probe order.
 */
struct TraceHop {
    /**
     * @brief IPv4 TTL or IPv6 Hop Limit used to send the probe.
     */
    int hop_limit_ = 0;

    /**
     * @brief Outcome for this hop.
     */
    HopStatus status_ = HopStatus::TIMEOUT;

    /**
     * @brief Numeric IP address of the ICMP responder, empty if unavailable.
     */
    std::string address_;

    /**
     * @brief Round-trip duration, valid for replies with an address.
     */
    std::chrono::microseconds round_trip_time_{};
};

}  // namespace XOS::NetIcmpTracer

#endif  // XOS_NET_ICMP_TRACER_TRACE_HOP_H
