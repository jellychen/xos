/**
 * @file websocket-endpoint.cc
 * @brief Adapts Winsock and POSIX socket lifetimes, polling and partial transfers.
 */

#include "websocket-endpoint.h"

#include <array>
#include <cerrno>
#include <cstddef>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace XOS::Interpreter::Detail {

namespace {

/**
 * @brief Listener startup diagnostics. The bind error includes the requested port.
 */
constexpr char kListenError[] = "Cannot listen on inspector port ";
#if defined(_WIN32)
constexpr char kWinsockError[] = "Cannot initialize Winsock";

/**
 * @brief Winsock represents both active and invalid socket handles as unsigned
 * integers.
 */
using Handle              = SOCKET;
using PollEntry           = WSAPOLLFD;
using AddressLength       = int;
using TransferLength      = int;
constexpr Handle kInvalid = INVALID_SOCKET;
#else

/**
 * @brief POSIX descriptors are signed and negative on failure.
 */
using Handle              = int;
using PollEntry           = pollfd;
using AddressLength       = socklen_t;
using TransferLength      = std::size_t;
constexpr Handle kInvalid = -1;
#endif

/**
 * @brief Distinguish interrupted or temporarily unavailable I/O from connection loss.
 * @return True when a later poll may succeed.
 */
[[nodiscard]] bool CanRetry() noexcept {
#if defined(_WIN32)

    /*
     * Read the thread-local error before calling any other Winsock function.
     */
    const auto error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

/**
 * @brief Enable an integer socket option on an open handle.
 * @param handle Borrowed operating system handle.
 * @param level Socket or TCP protocol level.
 * @param option Platform option identifier.
 * @return True if the option was applied.
 */
[[nodiscard]] bool Enable(Handle handle, int level, int option) noexcept {
    /*
     * Both APIs accept a native integer through a byte pointer.
     */
    const int value = 1;
    return setsockopt(
               handle, level, option, reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
}

/**
 * @brief Ensure that no peer can block the network loop.
 * @param handle Open socket owned by the caller.
 * @return True when nonblocking mode is active.
 */
[[nodiscard]] bool Configure(Handle handle) noexcept {
#if defined(_WIN32)

    /*
     * Winsock requires a pointer to the requested mode.
     */
    u_long enabled = 1;
    return ioctlsocket(handle, FIONBIO, &enabled) == 0;
#else

    /*
     * Preserve existing status flags and prevent inheritance across exec.
     */
    const int flags = fcntl(handle, F_GETFL);
    return flags >= 0 && fcntl(handle, F_SETFL, flags | O_NONBLOCK) == 0 &&
           fcntl(handle, F_SETFD, FD_CLOEXEC) == 0;
#endif
}

}  // namespace

/**
 * @brief Close the descriptor and release Winsock if this endpoint started it.
 */
WebSocketEndpoint::~WebSocketEndpoint() {
    if (handle_ != kInvalid) {
#if defined(_WIN32)
        closesocket(handle_);
#else
        close(handle_);
#endif
    }
#if defined(_WIN32)
    if (started_) {
        WSACleanup();
    }
#endif
}

/**
 * @brief Start listening on IPv4 loopback once.
 * @param port Requested port, or zero to let the OS select a free port.
 * @return Actual port in host byte order.
 * @throws std::runtime_error If initialization, binding or listening fails.
 */
std::uint16_t WebSocketEndpoint::Listen(std::uint16_t port) {
#if defined(_WIN32)

    /*
     * Balance a successful startup even when later initialization fails.
     */
    WSADATA data{};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        throw std::runtime_error(kWinsockError);
    }
    started_ = true;

    /*
     * Windows must prevent a second listener from sharing the selected address.
     */
    constexpr int kBindOption = SO_EXCLUSIVEADDRUSE;
#else

    /*
     * Permit prompt reuse after the previous local server has stopped.
     */
    constexpr int kBindOption = SO_REUSEADDR;
#endif

    /*
     * Use a numeric loopback address so name resolution cannot widen the listener
     * scope.
     */
    sockaddr_in local{};
    local.sin_family      = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    local.sin_port        = htons(port);
    auto*         address = reinterpret_cast<sockaddr*>(&local);
    AddressLength size    = sizeof(local);
    handle_               = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (handle_ == kInvalid || !Configure(handle_) || !Enable(handle_, SOL_SOCKET, kBindOption) ||
        bind(handle_, address, size) != 0 ||
        listen(handle_, static_cast<int>(kWebSocketEvents - 1)) != 0 ||
        getsockname(handle_, address, &size) != 0) {
        throw std::runtime_error(kListenError + std::to_string(port));
    }
    return ntohs(local.sin_port);
}

/**
 * @brief Accept a nonblocking peer and disable delayed TCP writes.
 * @param peer Fresh endpoint that owns the descriptor even if configuration fails.
 * @return True when the peer is ready. Destroy it on failure.
 */
bool WebSocketEndpoint::Accept(WebSocketEndpoint& peer) const noexcept {
    peer.handle_ = accept(handle_, nullptr, nullptr);
    if (peer.handle_ == kInvalid || !Configure(peer.handle_)) {
        return false;
    }

#if defined(__APPLE__)

    /*
     * Darwin suppresses SIGPIPE per socket. Linux applies it to each send below.
     */
    if (!Enable(peer.handle_, SOL_SOCKET, SO_NOSIGPIPE)) {
        return false;
    }
#endif
    return Enable(peer.handle_, IPPROTO_TCP, TCP_NODELAY);
}

/**
 * @brief Receive a bounded portion of a stream.
 * @param buffer Writable scratch storage smaller than INT_MAX bytes.
 * @return Bytes received, zero to retry, or minus one on EOF or failure.
 */
int WebSocketEndpoint::Read(std::span<char> buffer) const noexcept {
    /*
     * A zero-byte receive means the remote endpoint has shut down its stream.
     */
    const auto count = recv(handle_, buffer.data(), static_cast<TransferLength>(buffer.size()), 0);
    if (count > 0) {
        return static_cast<int>(count);
    }
    return count < 0 && CanRetry() ? 0 : -1;
}

/**
 * @brief Write part of a nonempty response without blocking.
 * @param bytes Unsent bytes borrowed for this call, smaller than INT_MAX.
 * @return Bytes sent, zero to retry, or minus one on failure.
 */
int WebSocketEndpoint::Write(std::string_view bytes) const noexcept {
#if defined(MSG_NOSIGNAL)

    /*
     * Prevent closed connections from raising a process-wide SIGPIPE.
     */
    constexpr int kFlags = MSG_NOSIGNAL;
#else

    /*
     * Winsock and configured Darwin sockets need no send flags.
     */
    constexpr int kFlags = 0;
#endif

    /*
     * Keep partial progress so a large message can span several writable events.
     */
    const auto count =
        send(handle_, bytes.data(), static_cast<TransferLength>(bytes.size()), kFlags);
    if (count > 0) {
        return static_cast<int>(count);
    }
    return count < 0 && CanRetry() ? 0 : -1;
}

/**
 * @brief Wait for a bounded set of listener and peer events.
 * @param events Borrowed nonempty event list, at most kWebSocketEvents entries.
 * @param timeoutMs Maximum wait in milliseconds.
 * @return Number of ready sockets, zero on timeout or interruption, minus one on
 * failure.
 */
int WebSocketEndpoint::Poll(std::span<WebSocketEvent> events, int timeoutMs) noexcept {
    if (events.empty() || events.size() > kWebSocketEvents) {
        return -1;
    }

    /*
     * Build native poll descriptors only for occupied slots.
     */
    std::array<PollEntry, kWebSocketEvents> entries{};
    for (std::size_t i = 0; i < events.size(); ++i) {
        entries[i].fd = events[i].endpoint_->handle_;
        if (events[i].readable_) {
            entries[i].events |= POLLIN;
        }
        if (events[i].writable_) {
            entries[i].events |= POLLOUT;
        }
    }

#if defined(_WIN32)

    /*
     * Winsock uses a 32-bit count even for a 64-bit target.
     */
    const int count = WSAPoll(entries.data(), static_cast<ULONG>(events.size()), timeoutMs);
#else

    /*
     * POSIX defines the count type separately from the descriptor type.
     */
    const int count = poll(entries.data(), static_cast<nfds_t>(events.size()), timeoutMs);
#endif
    if (count <= 0) {
        return count < 0 && !CanRetry() ? -1 : 0;
    }

    /*
     * Report readiness in the caller's slot order, including terminal events.
     */
    for (std::size_t i = 0; i < events.size(); ++i) {
        /*
         * Readiness bits apply only to the current poll.
         */
        const auto flags    = entries[i].revents;
        events[i].readable_ = (flags & POLLIN) != 0;
        events[i].writable_ = (flags & POLLOUT) != 0;
        events[i].failed_   = (flags & (POLLERR | POLLHUP | POLLNVAL)) != 0;
    }
    return count;
}

}  // namespace XOS::Interpreter::Detail
