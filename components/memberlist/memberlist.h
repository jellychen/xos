/**
 * @file memberlist.h
 * @brief Independent memberlist node with synchronous and nonblocking entry points.
 */

#ifndef XOS_MEMBERLIST_MEMBERLIST_H
#define XOS_MEMBERLIST_MEMBERLIST_H

#include "config.h"
#include "event.h"
#include "open-result.h"
#include "result.h"
#include "system-support.h"
#include "transport.h"

#include <deque>
#include <functional>
#include <future>
#include <mutex>

namespace XOS::Memberlist {

namespace Detail {

class Engine;

}

/**
 * @brief Completion callback invoked once on the thread that dispatches it.
 */
using CompletionCallback = std::function<void(Result)>;

/**
 * @brief Owns a cluster participant and all in-flight protocol operations.
 * @details Public methods are serialized internally. Either call Poll regularly or use Start
 *          on a target with native threads. Dispose of the node only after ending external calls.
 */
class Memberlist {
public:

    /**
     * @brief Creates a native node and optionally joins a known peer.
     * @param name Unique cluster name.
     * @param seed Optional hostname or numeric seed with a port.
     * @param port Local UDP and TCP port. Zero asks the OS to choose a free port.
     * @return Created node or startup error.
     */
    [[nodiscard]] static OpenResult
    Open(std::string_view name, std::string_view seed = {}, std::uint16_t port = 7946);

    /**
     * @brief Creates a native node with standard LAN settings.
     * @param name Unique cluster name.
     * @param error Error set if configuration or native socket setup fails.
     * @return Configured node or null on failure.
     */
    [[nodiscard]] static std::unique_ptr<Memberlist> Create(
        std::string_view name,
        std::error_code& error);

    /**
     * @brief Creates a node with native UDP and TCP.
     * @param config Local configuration copied into the node.
     * @param error Error set if the node cannot be created.
     * @return Owned node or null on failure.
     */
    [[nodiscard]] static std::unique_ptr<Memberlist> Create(
        const Config&    config,
        std::error_code& error);

    /**
     * @brief Creates a node using a caller-provided transport.
     * @param config Local configuration copied into the node.
     * @param transport Exclusive transport ownership.
     * @param error Error set if the node cannot be created.
     * @return Owned node or null on failure.
     */
    [[nodiscard]] static std::unique_ptr<Memberlist>
    Create(const Config& config, std::unique_ptr<Transport>&& transport, std::error_code& error);

    /**
     * @brief Stops the node and releases all resources.
     */
    ~Memberlist();

    /**
     * @brief Registers this node with the shared background I/O worker.
     * @return Zero on success or a thread availability error.
     */
    [[nodiscard]] std::error_code Start();

    /**
     * @brief Advances available network I/O and protocol deadlines.
     * @details Services I/O in manual mode and dispatches completed callbacks in either mode.
     */
    void Poll();

    /**
     * @brief Announces departure and then releases this node's network resources.
     * @param timeout Maximum time to send the departure announcement.
     * @return Outcome of the departure. Resources are always released.
     */
    [[nodiscard]] Result Close(std::chrono::milliseconds timeout = {});

    /**
     * @brief Stops worker and transport and cancels pending futures.
     */
    void Shutdown();

    /**
     * @brief Resolves and joins a seed in one call.
     * @param seed Hostname, IP literal, host:port or [IPv6]:port. Port defaults to 7946.
     * @param timeout Maximum time for TCP joins, excluding DNS.
     * @return Join result including resolver and transport failures.
     */
    [[nodiscard]] Result Join(std::string_view seed, std::chrono::milliseconds timeout = {});

    /**
     * @brief Joins one numeric seed without performing DNS.
     * @param seed Numeric seed endpoint.
     * @param timeout Maximum time to wait for the TCP join.
     * @return Future for the seed exchange.
     */
    [[nodiscard]] std::future<Result> JoinAsync(
        const Address&            seed,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Joins one or more seeds by TCP state exchange.
     * @param seeds Numeric seed addresses to contact.
     * @param timeout Maximum time to wait for the operation.
     * @return Ready result including the number of joined seeds.
     */
    [[nodiscard]] Result Join(
        std::span<const Address>  seeds,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Starts a nonblocking join across the provided seeds.
     * @param seeds Numeric seed endpoints copied before return.
     * @param timeout Maximum time to wait for the operation.
     * @return Future resolved when all seed exchanges finish.
     */
    [[nodiscard]] std::future<Result> JoinAsync(
        std::span<const Address>  seeds,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Starts a join against a seed with a known node name.
     * @param endpoint Remote numeric endpoint.
     * @param name Expected remote node name.
     * @param timeout Maximum time to wait for the operation.
     * @return Future with the join result.
     */
    [[nodiscard]] std::future<Result> JoinAsync(
        const Address&            endpoint,
        std::string_view          name,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Announces a voluntary shutdown and waits for gossip propagation.
     * @param timeout Maximum time to wait for the operation.
     * @return Completion status.
     */
    [[nodiscard]] Result Leave(std::chrono::milliseconds timeout = {});

    /**
     * @brief Starts gossiping a voluntary departure.
     * @param timeout Maximum time to wait for the operation.
     * @return Future resolved when the announcement is sent or the deadline passes.
     */
    [[nodiscard]] std::future<Result> LeaveAsync(std::chrono::milliseconds timeout = {});

    /**
     * @brief Sends one direct UDP probe and waits for the acknowledgement.
     * @param endpoint Remote numeric endpoint.
     * @param name Expected remote node name.
     * @param timeout Maximum time to wait for the operation.
     * @return Acknowledgement, including elapsed time and payload.
     */
    [[nodiscard]] Result
    Ping(const Address& endpoint, std::string_view name, std::chrono::milliseconds timeout = {});

    /**
     * @brief Sends one direct UDP probe without waiting for acknowledgement.
     * @param endpoint Remote numeric endpoint.
     * @param name Expected remote node name.
     * @param timeout Maximum time to wait for the operation.
     * @return Future for the acknowledgement result.
     */
    [[nodiscard]] std::future<Result> PingAsync(
        const Address&            endpoint,
        std::string_view          name,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Sends an application message over UDP.
     * @param endpoint Remote numeric endpoint.
     * @param payload Application bytes copied before this call returns.
     * @return Zero on send success or a transport error.
     */
    [[nodiscard]] std::error_code SendBestEffort(
        const Address&                endpoint,
        std::span<const std::uint8_t> payload);

    /**
     * @brief Sends an application message over UDP with a known target name.
     * @param endpoint Remote numeric endpoint.
     * @param name Expected remote node name.
     * @param payload Application bytes copied before this call returns.
     * @return Zero on send success or a transport error.
     */
    [[nodiscard]] std::error_code SendBestEffort(
        const Address&                endpoint,
        std::string_view              name,
        std::span<const std::uint8_t> payload);

    /**
     * @brief Sends application bytes reliably by member name.
     * @param name Name of an active member.
     * @param payload Bytes to send.
     * @param timeout Maximum time for connection and write.
     * @return Write outcome.
     */
    [[nodiscard]] Result Send(
        std::string_view              name,
        std::span<const std::uint8_t> payload,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Starts a nonblocking reliable write by member name.
     * @param name Name of an active member.
     * @param payload Bytes copied before returning.
     * @param timeout Maximum time for connection and write.
     * @return Future for the write outcome.
     */
    [[nodiscard]] std::future<Result> SendAsync(
        std::string_view              name,
        std::span<const std::uint8_t> payload,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Sends application data over a TCP stream.
     * @param endpoint Remote numeric endpoint.
     * @param payload Application bytes copied before this call returns.
     * @param timeout Maximum time to wait for the operation.
     * @return Completion status of the write.
     */
    [[nodiscard]] Result SendReliable(
        const Address&                endpoint,
        std::span<const std::uint8_t> payload,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Starts an asynchronous application write over TCP.
     * @param endpoint Remote numeric endpoint.
     * @param payload Application bytes copied before this call returns.
     * @param timeout Maximum time to wait for the operation.
     * @return Future for the write, with no application receipt acknowledgement.
     */
    [[nodiscard]] std::future<Result> SendReliableAsync(
        const Address&                endpoint,
        std::span<const std::uint8_t> payload,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Starts an asynchronous application write to a named node.
     * @param endpoint Remote numeric endpoint.
     * @param name Expected remote node name.
     * @param payload Application bytes copied before this call returns.
     * @param timeout Maximum time to wait for the operation.
     * @return Future for the write.
     */
    [[nodiscard]] std::future<Result> SendReliableAsync(
        const Address&                endpoint,
        std::string_view              name,
        std::span<const std::uint8_t> payload,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Publishes new local metadata and waits for gossip propagation.
     * @param metadata At most 512 bytes of application metadata.
     * @param timeout Maximum time to wait for the operation.
     * @return Completion status.
     */
    [[nodiscard]] Result UpdateNode(
        std::span<const std::uint8_t> metadata,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Publishes new metadata without waiting for gossip propagation.
     * @param metadata At most 512 bytes copied before returning.
     * @param timeout Maximum time to wait for the operation.
     * @return Future for transmission of the update.
     */
    [[nodiscard]] std::future<Result> UpdateNodeAsync(
        std::span<const std::uint8_t> metadata,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Queues application data for epidemic retransmission.
     * @param payload Application bytes copied before this call returns.
     * @return Zero if queued or an error for an invalid payload or stopped node.
     */
    [[nodiscard]] std::error_code Broadcast(std::span<const std::uint8_t> payload);

    /**
     * @brief Delivers a future's result through a callback on the next Poll.
     * @param future Pending asynchronous operation, ownership transferred.
     * @param callback Callback invoked outside the node's internal locks.
     */
    void OnComplete(std::future<Result>&& future, CompletionCallback&& callback);

    /**
     * @brief Joins a numeric seed and dispatches its result through Poll.
     * @param seed Numeric seed endpoint.
     * @param callback Completion callback.
     * @param timeout Deadline for the join.
     */
    void JoinAsync(
        const Address&            seed,
        CompletionCallback&&      callback,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Sends a reliable message by member name and reports the write result through Poll.
     * @param name Known peer name.
     * @param payload Bytes copied before returning.
     * @param callback Completion callback.
     * @param timeout Deadline for connection and write.
     */
    void SendAsync(
        std::string_view              name,
        std::span<const std::uint8_t> payload,
        CompletionCallback&&          callback,
        std::chrono::milliseconds     timeout = {});

    /**
     * @brief Dispatches the result of a direct UDP ping through Poll.
     * @param endpoint Destination address.
     * @param name Expected peer name.
     * @param callback Completion callback.
     * @param timeout Deadline for the acknowledgement.
     */
    void PingAsync(
        const Address&            endpoint,
        std::string_view          name,
        CompletionCallback&&      callback,
        std::chrono::milliseconds timeout = {});

    /**
     * @brief Announces a voluntary departure and dispatches its result through Poll.
     * @param callback Completion callback.
     * @param timeout Deadline for dissemination.
     */
    void LeaveAsync(CompletionCallback&& callback, std::chrono::milliseconds timeout = {});

    /**
     * @brief Replaces application state attached to future push/pull operations.
     * @param state User state bytes copied before returning.
     * @return Zero on success or an error if the state is too large.
     */
    [[nodiscard]] std::error_code SetLocalState(std::span<const std::uint8_t> state);

    /**
     * @brief Replaces the keyring atomically, making the first key the primary.
     * @param keys New keyring, including any previous keys needed for a rolling rotation.
     * @return Zero on success or an error for an invalid or unusable keyring.
     */
    [[nodiscard]] std::error_code SetKeys(std::span<const Bytes> keys);

    /**
     * @brief Gets the local advertisement.
     * @return A copy including assigned port and incarnation.
     */
    [[nodiscard]] Node LocalNode() const;

    /**
     * @brief Gets members that are alive or suspected.
     * @return A snapshot owned by the caller.
     */
    [[nodiscard]] std::vector<Node> Members() const;

    /**
     * @brief Counts members that are alive or suspected.
     * @return Current count including self while active.
     */
    [[nodiscard]] std::size_t NumMembers() const;

    /**
     * @brief Gets the local health score used to widen probe deadlines.
     * @return Zero for a healthy node, with larger values representing degraded health.
     */
    [[nodiscard]] unsigned GetHealthScore() const;

    /**
     * @brief Gets the configured outgoing wire protocol version.
     * @return Current protocol version in the range 1 to 5.
     */
    [[nodiscard]] std::uint8_t ProtocolVersion() const;

    /**
     * @brief Takes queued join, leave, update and application events.
     * @return Events in receipt order.
     */
    [[nodiscard]] std::vector<Event> DrainEvents();

private:

    /**
     * @brief Adopts the protocol engine.
     * @param engine Exclusive ownership of a configured engine.
     */
    explicit Memberlist(std::unique_ptr<Detail::Engine>&& engine);

    /**
     * @brief Waits for one operation while servicing the local transport.
     * @param future Future created by this node.
     * @return Result supplied by the operation.
     */
    Result Wait(std::future<Result>&& future);

    /**
     * @brief Submits one operation with optional automatic worker activation.
     * @param background Whether the caller requested background progress.
     * @param action Function that starts the operation with the engine lock held.
     * @return Operation's future.
     */
    template <typename Action>
    std::future<Result> Submit(bool background, Action&& action);

    /**
     * @brief Runs ready callbacks outside all node locks.
     */
    void DispatchCallbacks();

    /**
     * @brief Protects callbacks waiting for a future to complete.
     */
    std::mutex                                                     callbacks_mutex_;
    std::deque<std::pair<std::future<Result>, CompletionCallback>> callbacks_;

    /**
     * @brief Owns the transport, timers and member table.
     */
    std::unique_ptr<Detail::Engine> engine_;
};

}

#endif
