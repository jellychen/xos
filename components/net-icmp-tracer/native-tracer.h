/**
 * @file native-tracer.h
 * @brief Shares address selection and the ordered probe loop across native backends.
 */

#ifndef XOS_NET_ICMP_TRACER_NATIVE_TRACER_H
#define XOS_NET_ICMP_TRACER_NATIVE_TRACER_H

#include "trace-options.h"
#include "trace-result.h"

#include <string>
#include <utility>

#if defined(_WIN32)
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace XOS::NetIcmpTracer::Detail {

/**
 * @brief Resolve a destination and try the eligible addresses in resolver order.
 * @param destination NUL-terminated hostname or IP address.
 * @param options Validated probe settings.
 * @return Result from the selected address, or the error if no trace can start.
 */
[[nodiscard]] TraceResult TraceNative(const std::string& destination, const TraceOptions& options);

/**
 * @brief Trace one resolved address using the platform-specific backend.
 * @param address Address and family selected by the resolver.
 * @param options Validated probe settings.
 * @param result Destination and output for hops and completion status.
 */
void TraceAddress(const addrinfo& address, const TraceOptions& options, TraceResult& result);

/**
 * @brief Format an IPv4 or IPv6 socket address without a reverse DNS lookup.
 * @param address Socket address with a supported family.
 * @param length Size of the socket address, in bytes.
 * @return Numeric address, or an empty string if it cannot be formatted.
 */
[[nodiscard]] std::string FormatAddress(const sockaddr* address, socklen_t length);

/**
 * @brief Collect one probe result per TTL or Hop Limit.
 * @param options Validated bounds and timeout.
 * @param result Selected destination and output for ordered hops.
 * @param probe Callback that fills a hop and returns zero or a native error.
 * @param classifyError Callback that maps native failures to trace status.
 */
template <typename Probe, typename ClassifyError>
void TraceHops(
    const TraceOptions& options,
    TraceResult&        result,
    Probe&&             probe,
    ClassifyError&&     classifyError) {
    for (int hopLimit = 1; hopLimit <= options.max_hops_; ++hopLimit) {
        // The default hop records a timeout if the probe receives no matching reply.
        TraceHop hop;
        hop.hop_limit_ = hopLimit;
        if (const auto error = probe(hop); error != 0) {
            result.status_       = classifyError(error);
            result.native_error_ = static_cast<int>(error);
            return;
        }

        // Remember the terminal reply before transferring the address into the result.
        const auto status = hop.status_;
        result.hops_.push_back(std::move(hop));
        if (status == HopStatus::ECHO_REPLY || status == HopStatus::UNREACHABLE) {
            result.status_ =
                status == HopStatus::ECHO_REPLY ? TraceStatus::REACHED : TraceStatus::UNREACHABLE;
            return;
        }
    }

    result.status_ = TraceStatus::MAX_HOPS;
}

}  // namespace XOS::NetIcmpTracer::Detail

#endif  // XOS_NET_ICMP_TRACER_NATIVE_TRACER_H
