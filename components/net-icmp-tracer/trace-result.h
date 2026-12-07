/**
 * @file trace-result.h
 * @brief Reports discovered hops and the reason a trace stopped.
 */

#ifndef XOS_NET_ICMP_TRACER_TRACE_RESULT_H
#define XOS_NET_ICMP_TRACER_TRACE_RESULT_H

#include "trace-hop.h"

#include <string>
#include <vector>

namespace XOS::NetIcmpTracer {

/**
 * @brief Describes how the ICMP route trace ended.
 */
enum class TraceStatus {
    /**
     * @brief An Echo Reply arrived from the destination.
     */
    REACHED,

    /**
     * @brief The trace used every configured hop without reaching the destination.
     */
    MAX_HOPS,

    /**
     * @brief A node or the operating system reported an unreachable destination.
     */
    UNREACHABLE,

    /**
     * @brief The platform or IP family cannot perform the trace.
     */
    UNSUPPORTED,

    /**
     * @brief The destination text or probe options are invalid.
     */
    INVALID_ARGUMENT,

    /**
     * @brief The destination did not resolve to a usable IP address.
     */
    RESOLUTION_FAILED,

    /**
     * @brief The process or sandbox lacks permission to open a socket or send a probe.
     */
    PERMISSION_DENIED,

    /**
     * @brief The operating system or runtime aborted the trace.
     */
    SYSTEM_ERROR,
};

/**
 * @brief Contains the chosen destination, ordered hops and completion status.
 */
struct TraceResult {
    /**
     * @brief Reason the trace ended, including partial traces.
     */
    TraceStatus status_ = TraceStatus::UNSUPPORTED;

    /**
     * @brief Numeric address chosen for probing, empty if no address was selected.
     */
    std::string destination_;

    /**
     * @brief One entry per completed probe, including those that timed out.
     */
    std::vector<TraceHop> hops_;

    /**
     * @brief Native error or resolver code when available, zero otherwise.
     */
    int native_error_ = 0;
};

}  // namespace XOS::NetIcmpTracer

#endif  // XOS_NET_ICMP_TRACER_TRACE_RESULT_H
