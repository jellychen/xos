/**
 * @file link-probe.h
 * @brief Exposes the synchronous and asynchronous network diagnostic entry points.
 */

#ifndef XOS_LINK_PROBE_LINK_PROBE_H
#define XOS_LINK_PROBE_LINK_PROBE_H

#include "options.h"
#include "result.h"

#include "common/thread/stop-token.h"

#include <cstdint>
#include <future>
#include <string_view>

namespace XOS::LinkProbe {

/**
 * @brief Report whether a native backend was compiled for the current platform.
 * @return True when the build has a socket backend. Runtime permissions may vary.
 */
[[nodiscard]] bool IsSupported() noexcept;

/**
 * @brief Wait on the caller thread for a diagnostic executed by the native reactor.
 * @param host Borrowed hostname or IP literal, with an optional IPv6 scope.
 * @param options Borrowed diagnostic settings.
 * @param stop Optional cancellation token. Windows waits for native completion before freeing
 * request buffers.
 * @return Completed samples and the reason the diagnostic ended. A reactor callback receives BUSY.
 * @throws std::system_error If the event loop cannot start.
 * @throws std::bad_alloc If input or result storage cannot be allocated.
 */
[[nodiscard]] Result
Run(std::string_view host, const Options& options = {}, XOS::Common::StopToken stop = {});

/**
 * @brief Submit the same diagnostic to the shared nonblocking I/O loop.
 * @param host Hostname or IP literal copied before this function returns.
 * @param options Settings copied before this function returns.
 * @param stop Optional cancellation token shared with the caller.
 * @return Future that can be released without waiting for the diagnostic.
 * @throws std::system_error If the event loop or system resolver cannot start.
 * @throws std::bad_alloc If the input or shared state cannot be allocated.
 * @details Socket waits share a readiness loop. The caller may cancel while a hostname is
 *          resolving. A system lookup already running may continue in the background.
 *          A full queue reports BUSY. get() propagates asynchronous exceptions.
 */
[[nodiscard]] std::future<Result>
RunAsync(std::string_view host, const Options& options = {}, XOS::Common::StopToken stop = {});

/**
 * @brief Measure the reachability and latency of a host with three ICMP Echo requests.
 * @param host Hostname or IP literal.
 * @param stop Optional cancellation token.
 * @return Ping samples and overall outcome.
 */
[[nodiscard]] inline Result Ping(std::string_view host, XOS::Common::StopToken stop = {}) {
    return Run(host, {}, stop);
}

/**
 * @brief Run the default ICMP Ping on the shared I/O loop.
 * @param host Hostname or IP literal copied by the asynchronous call.
 * @param stop Optional cancellation token.
 * @return Future containing the same result as Ping.
 */
[[nodiscard]] inline std::future<Result> PingAsync(
    std::string_view       host,
    XOS::Common::StopToken stop = {}) {
    return RunAsync(host, {}, stop);
}

/**
 * @brief Discover the route to a host with one ICMP request per hop.
 * @param host Hostname or IP literal.
 * @param stop Optional cancellation token.
 * @return Trace hops and overall outcome.
 */
[[nodiscard]] inline Result Trace(std::string_view host, XOS::Common::StopToken stop = {}) {
    return Run(host, {.mode_ = Mode::TRACE, .count_ = 1}, stop);
}

/**
 * @brief Run the default ICMP trace on the shared I/O loop.
 * @param host Hostname or IP literal copied by the asynchronous call.
 * @param stop Optional cancellation token.
 * @return Future containing the same result as Trace.
 */
[[nodiscard]] inline std::future<Result> TraceAsync(
    std::string_view       host,
    XOS::Common::StopToken stop = {}) {
    return RunAsync(host, {.mode_ = Mode::TRACE, .count_ = 1}, stop);
}

/**
 * @brief Check if one TCP service port accepts connections.
 * @param host Hostname or IP literal.
 * @param port Remote TCP port, in [1, 65535].
 * @param stop Optional cancellation token.
 * @return Connection outcome and timing when the port responded.
 */
[[nodiscard]] inline Result
CheckTcp(std::string_view host, int port, XOS::Common::StopToken stop = {}) {
    const auto checked = static_cast<std::uint16_t>(port >= 1 && port <= 65535 ? port : 0);
    return Run(host, {.mode_ = Mode::TCP_CONNECT, .count_ = 1, .port_ = checked}, stop);
}

/**
 * @brief Check one TCP service port on the shared I/O loop.
 * @param host Hostname or IP literal copied by the asynchronous call.
 * @param port Remote TCP port, in [1, 65535].
 * @param stop Optional cancellation token.
 * @return Future containing the same result as CheckTcp.
 */
[[nodiscard]] inline std::future<Result>
CheckTcpAsync(std::string_view host, int port, XOS::Common::StopToken stop = {}) {
    const auto checked = static_cast<std::uint16_t>(port >= 1 && port <= 65535 ? port : 0);
    return RunAsync(host, {.mode_ = Mode::TCP_CONNECT, .count_ = 1, .port_ = checked}, stop);
}

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_LINK_PROBE_H
