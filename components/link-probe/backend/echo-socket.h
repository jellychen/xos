/**
 * @file backend/echo-socket.h
 * @brief Owns the ICMP resources of one diagnostic.
 */

#ifndef XOS_LINK_PROBE_BACKEND_ECHO_SOCKET_H
#define XOS_LINK_PROBE_BACKEND_ECHO_SOCKET_H

#include "io-task.h"
#include "io-wait.h"

#include <optional>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Sends sequential ICMP probes on one diagnostic's address family.
 */
class EchoSocket {
public:

    /**
     * @brief Construct an empty socket owner without opening a native resource.
     */
    EchoSocket() = default;

    EchoSocket(const EchoSocket&)            = delete;
    EchoSocket& operator=(const EchoSocket&) = delete;

    /**
     * @brief Release the resources opened by earlier probes.
     */
    ~EchoSocket();

    /**
     * @brief Send one request and wait for the corresponding response.
     * @param address Destination, with the same IP family throughout this diagnostic.
     * @param hopLimit Outgoing hop limit, or zero throughout a direct ping.
     * @param deadline Absolute deadline for the reply.
     * @param stop Cancellation token.
     * @param wait Readiness interest owned by the caller.
     * @return Matching response, timeout, or native failure.
     */
    [[nodiscard]] IoTask<Sample> Send(
        const Address&         address,
        int                    hopLimit,
        Clock::time_point      deadline,
        XOS::Common::StopToken stop,
        IoWait&                wait);

private:

#if defined(_WIN32)
    /**
     * @brief Lazily opened IP Helper handle, or null before the first probe.
     */
    void* handle_ = nullptr;
#else
    /**
     * @brief The descriptor and its currently configured hop limit.
     */
    std::optional<Socket> socket_;
    int                   hop_limit_ = 0;

    /**
     * @brief Whether this Linux ping socket requires a separate descriptor per probe.
     */
    bool use_error_queue_ = false;
#endif
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_ECHO_SOCKET_H
