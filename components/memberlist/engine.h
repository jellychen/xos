/**
 * @file engine.h
 * @brief Owns the memberlist state machine and serializes access to the transport.
 */

#ifndef XOS_MEMBERLIST_ENGINE_H
#define XOS_MEMBERLIST_ENGINE_H

#include "broadcast-record.h"
#include "member-record.h"
#include "memberlist.h"
#include "pending-stream.h"
#include "probe.h"
#include "wire.h"
#include "worker.h"

#include <deque>
#include <map>
#include <mutex>
#include <random>

namespace XOS::Memberlist::Detail {

/**
 * @brief Protocol and transport state for one memberlist node.
 * @details Except Start and Shutdown, callers must hold mutex_.
 */
class Engine {
public:

    /**
     * @brief Creates the local membership singleton.
     * @param config Copied cluster options.
     * @param transport Owned transport.
     */
    Engine(const Config& config, std::unique_ptr<Transport>&& transport);

    /**
     * @brief Starts the optional worker thread.
     * @return Error code if worker creation fails.
     */
    std::error_code Start();

    /**
     * @brief Stops the worker, closes the transport and resolves all operations.
     */
    void Shutdown();

    /**
     * @brief Polls transport, runs timers and publishes ready changes.
     * @param now Current monotonic time.
     */
    void Tick(Clock::time_point now);

    /**
     * @brief Computes the delay before the next poll is required.
     * @param now Current monotonic time.
     * @return Time to the earliest pending deadline, bounded for housekeeping.
     */
    std::chrono::milliseconds NextDelay(Clock::time_point now) const;

    /**
     * @brief Records whether the engine worker owns polling.
     * @return True after successful worker startup.
     */
    bool HasWorker() const noexcept;

    /**
     * @brief Opens push/pull exchanges against seeds.
     * @param seeds Known endpoints for this join.
     * @param name Known node name for a single seed, when required.
     * @param timeout Time allowed for this operation.
     * @return Result future for the batch.
     */
    std::future<Result>
    Join(std::span<const Address> seeds, std::string_view name, std::chrono::milliseconds timeout);

    /**
     * @brief Announces a local departure.
     * @param timeout Time allowed for this operation.
     * @return Future for the outgoing gossip.
     */
    std::future<Result> Leave(std::chrono::milliseconds timeout);

    /**
     * @brief Changes and disseminates local metadata.
     * @param metadata New metadata bytes.
     * @param timeout Time allowed for this operation.
     * @return Future for the outgoing gossip.
     */
    std::future<Result> Update(
        std::span<const std::uint8_t> metadata,
        std::chrono::milliseconds     timeout);

    /**
     * @brief Sends a direct UDP ping.
     * @param target Remote numeric endpoint.
     * @param name Expected remote node name.
     * @param timeout Time allowed for this operation.
     * @return Future for the acknowledgement.
     */
    std::future<Result>
    Ping(const Address& target, std::string_view name, std::chrono::milliseconds timeout);

    /**
     * @brief Queues a user message over TCP.
     * @param target Remote numeric endpoint.
     * @param name Remote node name, if provided.
     * @param bytes Payload to copy.
     * @param timeout Time allowed for this operation.
     * @return Future for the write.
     */
    std::future<Result> SendReliable(
        const Address&                target,
        std::string_view              name,
        std::span<const std::uint8_t> bytes,
        std::chrono::milliseconds     timeout);

    /**
     * @brief Starts a reliable send using a name from the member table.
     * @param name Peer name to resolve locally.
     * @param bytes Application data to send.
     * @param timeout Deadline for connection and write.
     * @return Future for the transport result or unknown member error.
     */
    std::future<Result> SendNamed(
        std::string_view              name,
        std::span<const std::uint8_t> bytes,
        std::chrono::milliseconds     timeout);

    /**
     * @brief Sends application bytes over UDP.
     * @param target Remote numeric endpoint.
     * @param name Remote node name, if provided.
     * @param bytes Payload to copy.
     * @return Transport result.
     */
    std::error_code SendBestEffort(
        const Address&                target,
        std::string_view              name,
        std::span<const std::uint8_t> bytes);

    /**
     * @brief Adds application data to the gossip queue.
     * @param bytes User payload to copy.
     * @return Zero on successful enqueue.
     */
    std::error_code Broadcast(std::span<const std::uint8_t> bytes);

    /**
     * @brief Looks up the local member.
     * @return Reference valid while holding the engine lock.
     */
    MemberRecord& Self();

    /**
     * @brief Looks up the local member in read-only access.
     * @return Reference valid while holding the engine lock.
     */
    const MemberRecord& Self() const;

    /**
     * @brief Checks whether gossip has any reachable candidates.
     * @return True if another active member is known.
     */
    bool HasOtherMembers() const;

    /**
     * @brief Chooses distinct peers for gossip, probing, or anti-entropy.
     * @param limit Maximum contacts.
     * @param excluded Optional excluded node name.
     * @param includeDead Whether recent dead nodes may receive gossip.
     * @param now Current monotonic time.
     * @return Selected peers in random order.
     */
    std::vector<Node> SelectPeers(
        unsigned           limit,
        const std::string& excluded,
        bool               includeDead,
        Clock::time_point  now);

    /**
     * @brief Queues a bounded notification.
     * @param event Event whose ownership transfers.
     */
    void Emit(Event&& event);

    /**
     * @brief Expires confirmed suspicions and removes expired tombstones.
     * @param now Current monotonic time.
     */
    void TickMembership(Clock::time_point now);

    /**
     * @brief Applies or rejects an incoming alive advertisement.
     * @param node Member advertisement.
     * @param now Current monotonic time.
     */
    void ApplyAlive(const Node& node, Clock::time_point now);

    /**
     * @brief Starts or adds a witness to a suspicion.
     * @param node Member advertisement.
     * @param from Name of the witnessing member.
     * @param now Current monotonic time.
     */
    void ApplySuspect(const Node& node, const std::string& from, Clock::time_point now);

    /**
     * @brief Handles a confirmed failure or explicit departure.
     * @param node Member advertisement.
     * @param from Name of the witness or voluntarily leaving member.
     * @param now Current monotonic time.
     */
    void ApplyDead(const Node& node, const std::string& from, Clock::time_point now);

    /**
     * @brief Updates and gossips the incarnation after a conflicting report.
     * @param incarnation Incarnation from the received report.
     * @param now Current monotonic time.
     */
    void Refute(std::uint32_t incarnation, Clock::time_point now);

    /**
     * @brief Checks transport versions and application join admission.
     * @param message Decoded or outgoing wire message.
     * @return True if the snapshot can be merged.
     */
    bool ValidateMerge(const WireMessage& message) const;

    /**
     * @brief Applies validated remote membership and application state.
     * @param message Decoded or outgoing wire message.
     * @param from Transport source.
     * @param now Current monotonic time.
     */
    void Merge(const WireMessage& message, const Address& from, Clock::time_point now);

    /**
     * @brief Queues a bounded broadcast and supersedes older records for its node.
     * @param message Decoded or outgoing wire message.
     * @param key Node name for replaceable membership records.
     * @param completion Optional completion shared by this operation.
     */
    void Queue(
        const WireMessage&                 message,
        const std::string&                 key,
        const std::shared_ptr<Completion>& completion = {});

    /**
     * @brief Gossips to randomized peers and periodically starts TCP anti-entropy.
     * @param now Current monotonic time.
     */
    void TickGossip(Clock::time_point now);

    /**
     * @brief Encodes and sends one datagram with optional pending advertisements.
     * @param target Remote numeric endpoint.
     * @param message Decoded or outgoing wire message.
     * @param piggyback Whether to add queued gossip when space permits.
     * @return Send status.
     */
    std::error_code SendPacket(const Address& target, const WireMessage& message, bool piggyback);

    /**
     * @brief Adds framing and opportunistic gossip to a datagram.
     * @param target Remote numeric endpoint.
     * @param message Owned raw outgoing wire payload.
     * @param piggyback Whether to add pending announcements.
     * @return Send status.
     */
    std::error_code SendEncoded(const Address& target, Bytes&& message, bool piggyback);

    /**
     * @brief Starts a stream and records the expected response.
     * @param target Remote numeric endpoint.
     * @param message Decoded or outgoing wire message.
     * @param deadline Expiration time.
     * @param completion Optional completion shared by this operation.
     * @param error Optional destination for an immediate failure.
     * @return Live stream ID or zero.
     */
    StreamId Dial(
        const Address&                     target,
        const WireMessage&                 message,
        Clock::time_point                  deadline,
        const std::shared_ptr<Completion>& completion = {},
        std::error_code*                   error      = nullptr);

    /**
     * @brief Builds the request or reply for a state exchange.
     * @param joining Whether this fulfills an explicit join.
     * @return Current node table and user state.
     */
    WireMessage Snapshot(bool joining) const;

    /**
     * @brief Consumes one transport event.
     * @param packet New transport data or stream progress.
     * @param now Current monotonic time.
     */
    void HandlePacket(Packet&& packet, Clock::time_point now);

    /**
     * @brief Dispatches validated UDP commands.
     * @param message Decoded or outgoing wire message.
     * @param from Source endpoint.
     * @param now Current monotonic time.
     * @param depth Nesting depth of compound frames.
     */
    void HandleDatagram(
        const WireMessage& message,
        const Address&     from,
        Clock::time_point  now,
        unsigned           depth);

    /**
     * @brief Performs one complete stream request or reply.
     * @param message Decoded or outgoing wire message.
     * @param from Remote socket address.
     * @param id Live transport stream identifier.
     * @param now Current monotonic time.
     */
    void HandleStream(
        const WireMessage& message,
        const Address&     from,
        StreamId           id,
        Clock::time_point  now);

    /**
     * @brief Closes a stream and resolves a failed operation if present.
     * @param id Live transport stream identifier.
     * @param error Protocol or transport error.
     */
    void FinishStream(StreamId id, const std::error_code& error);

    /**
     * @brief Expires unanswered requests and incomplete messages.
     * @param now Current monotonic time.
     */
    void TickStreams(Clock::time_point now);

    /**
     * @brief Chooses an unused probe sequence number.
     * @return Nonzero sequence number.
     */
    std::uint32_t NextSequence();

    /**
     * @brief Advances direct, indirect and reliable probing deadlines.
     * @param now Current monotonic time.
     */
    void TickProbes(Clock::time_point now);

    /**
     * @brief Sends a direct probe and tracks its deadline.
     * @param node Member advertisement.
     * @param now Current monotonic time.
     * @param deadline Expiry of explicit probe, or time to stop an automatic probe.
     * @param completion Optional completion shared by this operation.
     * @return Initial send status.
     */
    std::error_code BeginProbe(
        const Node&                        node,
        Clock::time_point                  now,
        Clock::time_point                  deadline,
        const std::shared_ptr<Completion>& completion = {});

    /**
     * @brief Sends indirect probe requests and starts optional TCP fallback.
     * @param probe Pending automatic UDP probe.
     * @param sequence Original sequence number.
     * @param now Current monotonic time.
     */
    void BeginIndirect(Probe& probe, std::uint32_t sequence, Clock::time_point now);

    /**
     * @brief Handles ping, indirect, ACK and NACK messages.
     * @param message Decoded or outgoing wire message.
     * @param from Datagram sender.
     * @param now Current monotonic time.
     */
    void HandleProbe(const WireMessage& message, const Address& from, Clock::time_point now);

    /**
     * @brief Acknowledges a probe or applies its timeout.
     * @param sequence Pending probe sequence.
     * @param payload Acknowledgement bytes or null on failure.
     * @param now Current monotonic time.
     */
    void FinishProbe(std::uint32_t sequence, const Bytes* payload, Clock::time_point now);

    /**
     * @brief Completes a single operation exactly once.
     * @param completion Optional completion shared by this operation.
     * @param result Value moved into the completion promise.
     */
    static void Complete(const std::shared_ptr<Completion>& completion, Result&& result);

    /**
     * @brief Accumulates one result of a multi-seed join.
     * @param completion Optional completion shared by this operation.
     * @param error Zero for a successful seed exchange.
     */
    static void CompleteJoin(
        const std::shared_ptr<Completion>& completion,
        const std::error_code&             error);

    /**
     * @brief Resolves an operation with a portable error.
     * @param completion Optional completion shared by this operation.
     * @param error Failure code, or zero on success.
     */
    static void CompleteError(const std::shared_ptr<Completion>& completion, std::errc error);

    /**
     * @brief Serializes node state separately from worker startup and teardown.
     */
    mutable std::mutex mutex_;
    std::mutex         worker_mutex_;

    /**
     * @brief Owned configuration and socket or host transport.
     */
    Config                     config_;
    std::shared_ptr<Transport> transport_;

    /**
     * @brief Known members, retransmission queue and pending notifications.
     */
    std::map<std::string, MemberRecord, std::less<>> members_;
    std::deque<BroadcastRecord>                      broadcasts_;
    std::vector<Event>                               events_;

    /**
     * @brief Retained application and metadata bytes in the notification queue.
     */
    std::size_t event_bytes_ = 0;

    /**
     * @brief Open TCP frames and active direct or relayed UDP probes.
     */
    std::map<StreamId, PendingStream> streams_;
    std::map<std::uint32_t, Probe>    probes_;

    /**
     * @brief Next times for periodic gossip, anti-entropy and fault detection.
     */
    Clock::time_point next_gossip_;
    Clock::time_point next_push_pull_;
    Clock::time_point next_probe_;

    /**
     * @brief Monotonic probe counter, health and previous target for round-robin selection.
     */
    std::uint32_t next_sequence_ = 1;
    unsigned      health_        = 0;
    std::string   probe_cursor_;

    /**
     * @brief Random peer selection independent of the process worker.
     */
    std::mt19937 random_;

    /**
     * @brief Whether this node is registered and whether async calls may register it.
     */
    bool attached_         = false;
    bool automatic_worker_ = false;

    /**
     * @brief Retains the process worker for this node's registration lifetime.
     */
    std::shared_ptr<Worker> worker_handle_;

    /**
     * @brief Whether the local protocol has stopped or announced voluntary departure.
     */
    bool stopped_ = false;
    bool left_    = false;
};

}

#endif
