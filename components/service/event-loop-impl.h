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
#include <vector>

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
     * @param tls Optional PKCS#12 server identity.
     * @return Bound listener or a start error.
     */
    ListenResult
    Listen(const Endpoint& endpoint, Detail::Listener&& listener, const TlsOptions* tls = nullptr);

    /**
     * @brief Execute and validate a group of listener startups on this loop.
     * @param starters One result-producing startup callback per listener.
     * @return New listeners or the startup error and its index.
     */
    ListenBatchResult ListenAll(std::initializer_list<ListenerStarter> starters);

    /**
     * @brief Match a public result to its original loop.
     * @param result Result returned by a Listen method.
     * @return True when the result comes from this loop.
     */
    bool Owns(const ListenResult& result) const noexcept {
        return result.loop_id_ == loop_id_;
    }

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

    /**
     * @brief Native transport, or null if unavailable.
     */
    /**
     * @brief Set the observer for recoverable loop errors.
     * @param handler Runtime observer.
     * @return Empty on success or device_or_resource_busy during dispatch.
     */
    std::error_code SetErrorHandler(const ErrorHandler& handler);

    std::unique_ptr<Detail::Backend> backend_;
    /**
     * @brief Cross-thread request to stop an active Run.
     */
    std::atomic<bool> stop_{false};

private:

    /**
     * @brief Group currently recording listeners for rollback, or null.
     */
    std::vector<ListenResult>* startup_batch_ = nullptr;
    /**
     * @brief Loop identity used to reject handles from other loops.
     */
    const std::uintptr_t loop_id_;

    /**
     * @brief Dispatch a completed accept, read, or write.
     * @param event Native result with owned received bytes.
     */
    void Dispatch(Detail::IoEvent& event);

    /**
     * @brief Consume a buffered HTTP request and any frames received during its upgrade.
     * @param id Socket identity.
     * @param client HTTP or WebSocket session.
     * @param listener Owning application handlers.
     */
    void ProcessWeb(
        std::uintptr_t id, Detail::Connection& client, const Detail::Listener& listener);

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
     * @brief Start the selected mail protocol after the transport is ready.
     * @param client Newly accepted connection or completed TLS session.
     * @param listener Owning server.
     */
    void Greet(Detail::Connection& client, const Detail::Listener& listener);

    /**
     * @brief Fan out one MQTT publication within its own broker.
     * @param listener Owning MQTT listener identity.
     * @param topic Published topic name.
     * @param bytes Published payload.
     */
    void Publish(std::uintptr_t listener, std::string_view topic, std::string_view bytes);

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
     * @brief Report a connection or listener error without interrupting other services.
     * @param id Connection or listener identity.
     * @param error Original runtime error.
     */
    void Report(std::uintptr_t id, std::error_code error) noexcept;

    /**
     * @brief Arm a listener now, or schedule it for a later retry on failure.
     * @param id TCP listener or UDP source.
     * @param deferredError Optional error requiring delay before the next submission.
     */
    void Rearm(std::uintptr_t id, std::error_code deferredError = {});

    /**
     * @brief Expire idle connections at a bounded frequency.
     */
    void Expire();

    /**
     * @brief TCP listener handlers.
     */
    std::unordered_map<std::uintptr_t, Detail::Listener> listeners_;
    /**
     * @brief UDP socket to TCP ID.
     */
    std::unordered_map<std::uintptr_t, std::uintptr_t> datagrams_;
    /**
     * @brief Accepted streams.
     */
    std::unordered_map<std::uintptr_t, Detail::Connection> clients_;
    /**
     * @brief Sessions queued by application callbacks.
     */
    std::vector<std::uintptr_t> deferred_writes_;
    /**
     * @brief Active TCP limit.
     */
    /**
     * @brief Socket generations waiting after a failed accept or receive submission.
     */
    std::unordered_map<std::uintptr_t, std::chrono::steady_clock::time_point> rearm_;

    /**
     * @brief Optional runtime error callback.
     */
    ErrorHandler error_handler_;

    std::size_t max_connections_;
    /**
     * @brief Session idle limit.
     */
    std::chrono::milliseconds idle_timeout_;
    /**
     * @brief Next expiration pass.
     */
    std::chrono::steady_clock::time_point next_sweep_{};
    /**
     * @brief Backend initialization error.
     */
    std::error_code start_error_;
    /**
     * @brief Reentrancy guard for Poll.
     */
    bool dispatching_ = false;
    /**
     * @brief True while Run owns Poll.
     */
    bool running_ = false;
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_EVENT_LOOP_IMPL_H
