/**
 * @file backend/socket.h
 * @brief Owns native sockets and provides the operations shared by platform backends.
 */

#ifndef XOS_LINK_PROBE_BACKEND_SOCKET_H
#define XOS_LINK_PROBE_BACKEND_SOCKET_H

#include "../options.h"
#include "../sample.h"
#include "address.h"

#include <chrono>
#include <common/thread/stop-token.h>

namespace XOS::LinkProbe::Detail {

#if defined(_WIN32)
using SocketHandle                           = SOCKET;
inline constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
using SocketHandle                           = int;
inline constexpr SocketHandle kInvalidSocket = -1;
#endif

/**
 * @brief Owns a socket descriptor until it leaves scope.
 */
class Socket {
public:

    /**
     * @brief Take ownership of an open socket.
     * @param handle Native descriptor or the invalid sentinel.
     */
    explicit Socket(SocketHandle handle) noexcept;

    /**
     * @brief Close the native descriptor when valid.
     */
    ~Socket();

    Socket(const Socket&)            = delete;
    Socket& operator=(const Socket&) = delete;

    /**
     * @brief Borrow the descriptor for a native function call.
     * @return Descriptor valid for the lifetime of this object, or the invalid sentinel.
     */
    [[nodiscard]] SocketHandle Get() const noexcept;

private:

    /**
     * @brief Owned native descriptor.
     */
    SocketHandle handle_;
};

/**
 * @brief Indicates why a deadline-aware socket wait finished.
 */
enum class WaitStatus {
    /**
     * @brief I/O or a socket error is ready to be collected.
     */
    READY,
    /**
     * @brief The probe deadline elapsed.
     */
    TIMEOUT,
    /**
     * @brief The caller requested cancellation.
     */
    CANCELLED,
    /**
     * @brief The OS rejected the wait.
     */
    POLL_FAILED,
};

using Clock = std::chrono::steady_clock;

/**
 * @brief Initialize native socket services for the lifetime of the process.
 * @return Zero on success or a native error code.
 */
[[nodiscard]] int StartNetwork() noexcept;

/**
 * @brief Obtain the calling thread's last socket error.
 * @return A native socket error code.
 */
[[nodiscard]] int GetSocketError() noexcept;

/**
 * @brief Translate a terminal socket error into a sample without a measured reply.
 * @param code Native socket error.
 * @return Classified error with its original code.
 */
[[nodiscard]] Sample SocketError(int code);

/**
 * @brief Prevent socket operations from blocking beyond the diagnostic deadline.
 * @param socket Borrowed native descriptor.
 * @return Zero on success or a native error code.
 */
[[nodiscard]] int SetNonblocking(SocketHandle socket) noexcept;

/**
 * @brief Wait for a socket to be ready or for cancellation.
 * @param socket Borrowed native descriptor.
 * @param write Whether to wait for connection completion instead of a read.
 * @param deadline Monotonic deadline for the current probe.
 * @param stop Cancellation token.
 * @param error Receives the native error code when the wait fails.
 * @return Reason the wait ended.
 */
[[nodiscard]] WaitStatus WaitSocket(
    SocketHandle           socket,
    bool                   write,
    Clock::time_point      deadline,
    XOS::Common::StopToken stop,
    int&                   error) noexcept;

/**
 * @brief Resolve the first usable address in system resolver order.
 * @param host NUL-terminated hostname or address literal.
 * @param options Requested family and optional TCP port.
 * @param address Receives the selected native address.
 * @return Zero on success or a resolver error code.
 */
[[nodiscard]] int Resolve(const char* host, const Options& options, Address& address);

/**
 * @brief Format an address and its scope without running reverse DNS.
 * @param address Native IPv4 or IPv6 address.
 * @return Numeric address, or empty on a formatting failure.
 */
[[nodiscard]] std::string FormatAddress(const Address& address);

/**
 * @brief Attempt one nonblocking TCP connection.
 * @param address Resolved destination including its TCP port.
 * @param timeout Per-probe deadline in milliseconds.
 * @param stop Cancellation token.
 * @return TCP connect outcome, including connection time for a response.
 */
[[nodiscard]] Sample
ConnectTcp(const Address& address, std::chrono::milliseconds timeout, XOS::Common::StopToken stop);

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_SOCKET_H
