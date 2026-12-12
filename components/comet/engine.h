/**
 * @file engine.h
 * @brief Implements the shared asynchronous client and server runtime.
 */

#ifndef XOS_COMET_ENGINE_H
#define XOS_COMET_ENGINE_H

#include "backend/stream-transport.h"
#include "backend/credential-store.h"
#include "client/client.h"
#include "push-request.h"
#include "server/server.h"

#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

namespace XOS::Comet::Detail {

/**
 * @brief Sequences transports, frame parsing, timers and callbacks on one worker per endpoint.
 * @details The mutex publishes producer commands and protects the passphrase registry.
 *          Session and transport maps are accessed exclusively on the I/O worker.
 */
class ServerGroup;

class Engine final : public TransportObserver, public std::enable_shared_from_this<Engine> {
public:

    /**
     * @brief Configure outgoing targets.
     * @param options Client settings.
     * @param events Observer.
     */
    Engine(const ClientOptions& options, const EventHandler& events);

    /**
     * @brief Configure incoming peers.
     * @param options Server settings.
     * @param events Observer.
     * @param authenticate Optional additional credential validator.
     * @param credentials Shared server registry.
     * @param totalOnline Global authenticated session counter.
     * @param shard Listener's zero-based port offset.
     */
    Engine(
        const ServerOptions&                             options,
        const EventHandler&                              events,
        const Authenticator&                             authenticate,
        const std::shared_ptr<CredentialStore>&          credentials,
        const std::shared_ptr<std::atomic<std::size_t>>& totalOnline,
        std::size_t                                      shard);

    /**
     * @brief Start the worker once.
     * @return Thread creation or lifecycle status.
     */
    std::error_code Start();

    /**
     * @brief Request stop through the thread-safe native wake handle.
     */
    void Stop() noexcept;

    /**
     * @brief Drain on destruction, including safe destruction from a worker callback.
     */
    void Join() noexcept;

    /**
     * @brief Query the worker lifecycle.
     * @return Atomic state.
     */
    State GetState() const noexcept;

    /**
     * @brief Query distinct online sessions.
     * @return Atomic snapshot.
     */
    std::size_t OnlineCount() const noexcept;

    /**
     * @brief Queue a push.
     * @param session Target ID, or empty for broadcast.
     * @param data Payload.
     * @param command TEXT or BINARY.
     * @param compression Selected encoding.
     * @param completion Optional result callback.
     * @return Immediate submission status.
     */
    std::error_code Push(
        std::string_view   session,
        std::string_view   data,
        Command            command,
        Compression        compression,
        const PushHandler& completion);

    /**
     * @brief Insert or renew a passphrase.
     * @param passphrase Exact bytes.
     * @param ttl Validity.
     * @return Registry update status.
     */
    std::error_code SetPassphrase(std::string_view passphrase, std::chrono::milliseconds ttl);

    /**
     * @brief Remove a passphrase.
     * @param passphrase Exact bytes.
     * @return True if removed.
     */
    bool RemovePassphrase(std::string_view passphrase) noexcept;

    /**
     * @brief Ask the worker to send one diagnostic probe.
     * @return Immediate status.
     */
    std::error_code SendHello();

private:

    friend class ServerGroup;

    /**
     * @brief Allocate a generation.
     * @return New connection ID.
     */
    std::uint64_t NextId() noexcept override;
    /**
     * @brief Begin application authentication.
     * @param id Generation.
     * @param localPort Bound port.
     * @param peerPort Remote port.
     */
    void Connected(std::uint64_t id, std::uint16_t localPort, std::uint16_t peerPort) override;
    /**
     * @brief Process incoming frames.
     * @param id Generation.
     * @param bytes Stream fragment.
     */
    void Receive(std::uint64_t id, std::string_view bytes) override;
    /**
     * @brief Route a native failure.
     * @param id Generation, or zero for listener.
     * @param status Libuv status.
     */
    void Failed(std::uint64_t id, int status) override;
    /**
     * @brief Wake graceful shutdown when transport writes have finished draining.
     */
    void TransportDrained() noexcept override;

    /**
     * @brief Run the worker and drain native completions on exit.
     */
    void Run();
    /**
     * @brief Initialize the selected transport and start listening or dialing.
     */
    void Open();
    /**
     * @brief Advance graceful shutdown without blocking I/O.
     */
    void ShutdownTurn();
    /**
     * @brief Publish an allowed transition, with shutdown taking precedence.
     * @param next Requested state.
     * @return True if published or already current.
     */
    bool Transition(State next) noexcept;
    /**
     * @brief Check whether work can continue.
     * @return True during shutdown or after it.
     */
    bool IsStopping() const noexcept;
    /**
     * @brief Process a bounded turn of producer submissions and broadcast work.
     */
    void Execute();
    /**
     * @brief Process one push request.
     * @return True when its result is complete.
     */
    bool ProcessPush();
    /**
     * @brief Release one request's budget and notify its caller.
     * @param request Owned submission.
     */
    void Complete(PushRequest& request) noexcept;
    /**
     * @brief Deliver a worker event.
     * @param event Borrowed event fields.
     */
    void Notify(const Event& event) const noexcept;
    /**
     * @brief Construct a connection-scoped event.
     * @param kind Discriminator.
     * @param peer State.
     * @param error Optional associated failure.
     * @return Event borrowing from peer or options.
     */
    Event MakeEvent(Event::Kind kind, const PeerState& peer, std::error_code error = {})
        const noexcept;
    /**
     * @brief Send a control or push frame.
     * @param id Generation.
     * @param frame Owned wire bytes.
     * @param control Whether this is internal protocol traffic.
     * @return Native submission result.
     */
    std::error_code Send(std::uint64_t id, const Frame& frame, bool control = true);
    /**
     * @brief Erase a connection before delivering callbacks.
     * @param id Generation.
     * @param error Reason.
     * @param flush Preserve final authentication rejection.
     */
    void Drop(std::uint64_t id, std::error_code error = {}, bool flush = false);
    /**
     * @brief Arm a phase timeout.
     * @param peer Connection.
     * @param delay Milliseconds.
     * @param error Error delivered when the timeout elapses.
     */
    void Timeout(PeerState& peer, std::chrono::milliseconds delay, std::error_code error);
    /**
     * @brief Arm a phase timer without extending an existing absolute deadline.
     * @param peer Connection.
     * @param deadline Monotonic milliseconds.
     * @param error Error delivered when the timeout elapses.
     */
    void TimeoutAt(PeerState& peer, std::uint64_t deadline, std::error_code error);
    /**
     * @brief Start a connection or candidate-selection round.
     */
    void Dial();
    /**
     * @brief Resolve one target if needed.
     * @param peer Generation and endpoint index.
     */
    void Resolve(PeerState& peer);
    /**
     * @brief Consume an asynchronous DNS result.
     * @param request Native lookup state.
     * @param status Native result.
     * @param addresses Borrowed lookup results.
     */
    void Resolved(uv_getaddrinfo_t* request, int status, const addrinfo* addresses);
    /**
     * @brief Try the next resolved address.
     * @param peer Connection attempt.
     * @return Success when a connection started, or the last submission error.
     */
    std::error_code TryAddress(PeerState& peer);
    /**
     * @brief Close a failed native address before trying another DNS result.
     * @param peer Current connection attempt.
     * @param failure Error from the previous address.
     * @return Success if another address was submitted, or the final failure.
     */
    std::error_code FallbackAddress(PeerState& peer, std::error_code failure);
    /**
     * @brief Select the lowest-RTT verified candidate, or schedule a new round after failure.
     */
    void AdvanceClient();
    /**
     * @brief Process a server-side command.
     * @param peer Sender.
     * @param command Frame command.
     * @param body Borrowed bytes.
     * @return Protocol or send failure.
     */
    std::error_code ServerFrame(PeerState& peer, Command command, std::string_view body);
    /**
     * @brief Process a client-side command.
     * @param peer Sender.
     * @param command Frame command.
     * @param body Borrowed bytes.
     * @return Protocol or send failure.
     */
    std::error_code ClientFrame(PeerState& peer, Command command, std::string_view body);
    /**
     * @brief Validate a session and make it eligible for delivery.
     * @param peer Incoming peer.
     * @param body Initial authentication frame.
     * @return Authentication or send failure.
     */
    std::error_code Authenticate(PeerState& peer, std::string_view body);
    /**
     * @brief Register the current owner of a verified session.
     * @param peer Verified peer.
     * @return Result of sending authentication success.
     */
    std::error_code Activate(PeerState& peer);
    /**
     * @brief Remove a session from its hash and broadcast order.
     * @param peer Online peer.
     * @param decrement Whether the logical session went offline.
     */
    void Unlink(PeerState& peer, bool decrement = true) noexcept;
    /**
     * @brief Schedule a heartbeat challenge.
     * @param peer Authenticated connection.
     */
    void PingLater(PeerState& peer);
    /**
     * @brief Send HELLO and start tracking the round trip.
     * @param peer Active or candidate peer.
     * @return Native submission status.
     */
    std::error_code Probe(PeerState& peer);
    /**
     * @brief Report a user-requested HELLO result.
     * @param peer Measured peer.
     * @param error Timeout or transport error, if any.
     */
    void FinishHello(PeerState& peer, std::error_code error = {});
    /**
     * @brief Borrow the configured candidate or single endpoint.
     * @param index Candidate index.
     * @return Immutable target.
     */
    const Endpoint& Target(std::size_t index) const noexcept;

    /**
     * @brief Immutable role configuration and callbacks.
     */
    const bool          server_;
    const ClientOptions client_{};
    const ServerOptions server_options_{};
    const EventHandler  events_;
    const Authenticator authenticate_;
    /**
     * @brief Shard routing identity and registry shared by all server listeners.
     */
    const std::shared_ptr<CredentialStore>          credentials_;
    const std::shared_ptr<std::atomic<std::size_t>> total_online_;
    const std::size_t                               shard_ = 0;
    /**
     * @brief Worker lifecycle gate, producer queue and passphrase registry.
     */
    mutable std::mutex      mutex_;
    std::thread             worker_;
    bool                    hello_pending_  = false;
    bool                    hello_posted_   = false;
    std::size_t             pending_pushes_ = 0;
    std::size_t             pending_bytes_  = 0;
    std::deque<PushRequest> pushes_;
    std::uint64_t           stop_deadline_ = 0;
    /**
     * @brief Cross-thread state snapshots.
     */
    std::atomic<State>       state_{State::IDLE};
    std::atomic<bool>        notify_{true};
    std::atomic<std::size_t> online_{0};
    /**
     * @brief I/O-worker resources and protocol indexes. Session keys borrow the owning peer.
     */
    Loop                                                               loop_;
    std::unique_ptr<Transport>                                         transport_;
    std::unordered_map<std::uint64_t, PeerState>                       peers_;
    std::unordered_map<std::string_view, PeerState*>                   sessions_;
    std::unordered_map<uv_getaddrinfo_t*, std::unique_ptr<Resolution>> resolving_;
    std::optional<PushRequest>                                         active_push_;
    PeerState*                                                         first_online_ = nullptr;
    PeerState*                                                         last_online_  = nullptr;
    std::uint64_t                                                      epoch_        = 0;
    std::uint64_t                                                      last_id_      = 0;
    std::uint64_t                                                      selected_     = 0;
    std::uint32_t                                                      retry_        = 0;
    std::uint32_t                                                      sequence_     = 0;
    std::uint16_t                                                      listen_port_  = 0;
    Loop::TimerId   retry_timer_ = Loop::no_timer_;
    bool            starting_    = false;
    std::error_code last_failure_;
    std::error_code terminal_error_;
    /**
     * @brief Graceful transport drain deadline and one-shot alarm.
     */
    std::uint64_t shutdown_deadline_ = 0;
    Loop::TimerId shutdown_timer_    = Loop::no_timer_;
    std::string   decoded_;
};

}  // namespace XOS::Comet::Detail

#endif
