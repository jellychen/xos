/**
 * @file icmp-tracer.h
 * @brief Synchronous and asynchronous ICMP route tracing.
 */

#ifndef XOS_NET_ICMP_TRACER_ICMP_TRACER_H
#define XOS_NET_ICMP_TRACER_ICMP_TRACER_H

#include "system-support.h"
#include "trace-options.h"
#include "trace-result.h"

#include <functional>
#include <string_view>

namespace XOS::NetIcmpTracer {

/**
 * @brief Receives ownership of a finished trace result. The callback must not throw.
 */
using TraceCompletion = std::function<void(TraceResult)>;

/**
 * @brief Send one ICMP Echo Request per TTL or Hop Limit until the trace ends.
 * @param destination Borrowed hostname or unicast IPv4 or IPv6 address.
 * @param options Borrowed probe limits. The per-hop timeout starts after address resolution.
 * @return Ordered hops and completion status. Silent routers have empty addresses.
 * @throws std::bad_alloc If a result or socket address cannot be allocated.
 */
[[nodiscard]] TraceResult Trace(std::string_view destination, const TraceOptions& options = {});

/**
 * @brief Resolve and trace a destination on a worker thread when supported.
 * @param destination Hostname or unicast IP address copied before returning.
 * @param completion Owned callback invoked exactly once for a successful submission.
 * @param options Probe options copied before returning.
 * @return True if the callback was accepted. False if the callback is empty.
 * @details The callback runs on the worker, or inline on a platform without a backend.
 *          Its captures must remain valid until it runs. On a platform without a backend,
 *          the callback receives the same result that Trace would return.
 * @throws std::system_error If the worker cannot be started.
 * @throws std::bad_alloc If the input cannot be copied.
 */
[[nodiscard]] bool TraceAsync(
    std::string_view    destination,
    TraceCompletion     completion,
    const TraceOptions& options = {});

}  // namespace XOS::NetIcmpTracer

#endif  // XOS_NET_ICMP_TRACER_ICMP_TRACER_H
