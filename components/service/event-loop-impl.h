/**
 * @file event-loop-impl.h
 * @brief Declares event loop transport and protocol state.
 */

#ifndef XOS_SERVICE_EVENT_LOOP_IMPL_H
#define XOS_SERVICE_EVENT_LOOP_IMPL_H

#include "backend/backend.h"
#include "connection.h"
#include "listener.h"

#include <atomic>
#include <unordered_map>

namespace XOS::Service {

/**
 * @brief Owns loop state and sequences operations without dispatching to worker threads.
 */
class EventLoop::Impl {
public:

    /**
     * @brief Create transport and store resource limits.
     * @param maxConnections Maximum simultaneous TCP sessions.
     * @param idleTimeout Idle timeout, with zero disabling expiration.
     */
    Impl(std::size_t maxConnections, std::chrono::milliseconds idleTimeout);

    /**
     * @brief Bind a listener and atomically register its protocol handlers.
     * @param endpoint Borrowed address and port.
     * @param listener Owned handlers for the new listener.
     * @param tls Optional PEM paths for a TLS listener.
     * @return Bound listener or a start error.
     */
    ListenResult
    Listen(const Endpoint& endpoint, Detail::Listener&& listener, const TlsOptions* tls = nullptr);

    /**
     * @brief Remove the listener, its datagram socket and all related sessions.
     * @param id Listener identity.
     * @return True if removed.
     */
    bool Close(std::uintptr_t id) noexcept;

    /**
     * @brief Append a message to an upgraded connection and start pending writes.
     * @param id WebSocket session identity.
     * @param payload Borrowed UTF-8 text or binary data.
     * @param binary True for binary data.
     * @return Empty on success or an error.
     */
    std::error_code Send(std::uintptr_t id, std::string_view payload, bool binary);

    /**
     * @brief Advance bounded asynchronous work.
     * @param timeout Initial wait in milliseconds.
     * @return Empty on success or an event queue error.
     */
    std::error_code Poll(std::chrono::milliseconds timeout);

    /**
     * @brief Keep dispatching until stopped or an event queue fails.
     * @return Empty on a normal stop or the wait error.
     */
    std::error_code Run();

    std::unique_ptr<Detail::Backend> backend_;      ///< Native transport, or null if unavailable.
    std::atomic<bool>                stop_{false};  ///< Cross-thread request to stop an active Run.

private:

    /**
     * @brief Dispatch a completed accept, read, or write.
     * @param event Native result with owned received bytes.
     * @return Empty on success or a listener error.
     */
    std::error_code Dispatch(Detail::IoEvent& event);

    /**
     * @brief Process HTTP bytes and transition to WebSocket mode when accepted.
     * @param id Socket identity.
     * @param client Session input, output, and request state.
     * @param listener Owning application handlers.
     */
    void
    ProcessHttp(std::uintptr_t id, Detail::Connection& client, const Detail::Listener& listener);

    /**
     * @brief Process complete WebSocket frames available in a session buffer.
     * @param id Socket identity.
     * @param client Session input, output, and fragmentation state.
     * @param handler Application receiver.
     */
    void ProcessWebSocket(
        std::uintptr_t          id,
        Detail::Connection&     client,
        const WebSocketHandler& handler);

    /**
     * @brief Frame and answer complete length-prefixed DNS packets.
     * @param client Session input and output.
     * @param handler Application DNS receiver.
     */
    void ProcessDns(Detail::Connection& client, const DnsHandler& handler);

    /**
     * @brief Schedule a pending write or issue the next read when possible.
     * @param id Live stream identity.
     * @param client Per-session state.
     * @return Error when the necessary operation cannot be scheduled.
     */
    std::error_code Advance(std::uintptr_t id, Detail::Connection& client);

    /**
     * @brief Close and forget a client, optionally delivering its WebSocket close event.
     * @param id Socket identity.
     * @param notify Deliver CLOSE for an upgraded connection.
     */
    void Drop(std::uintptr_t id, bool notify);

    /**
     * @brief Expire idle connections at a bounded frequency.
     */
    void Expire();

    std::unordered_map<std::uintptr_t, Detail::Listener>   listeners_;  ///< TCP listener handlers.
    std::unordered_map<std::uintptr_t, std::uintptr_t>     datagrams_;  ///< UDP socket to TCP ID.
    std::unordered_map<std::uintptr_t, Detail::Connection> clients_;    ///< Accepted streams.
    std::size_t                                            max_connections_;  ///< Active TCP limit.
    std::chrono::milliseconds                              idle_timeout_;  ///< Session idle limit.
    std::chrono::steady_clock::time_point next_sweep_{};         ///< Next expiration pass.
    std::error_code                       start_error_;          ///< Backend initialization error.
    bool                                  dispatching_ = false;  ///< Reentrancy guard for Poll.
    bool                                  running_     = false;  ///< True while Run owns Poll.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_EVENT_LOOP_IMPL_H
