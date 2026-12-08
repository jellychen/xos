/**
 * @file engine.cc
 * @brief Lifecycle management and application operations for the protocol engine.
 */

#include "engine.h"
#include "worker.h"

#include <algorithm>
#include <limits>

namespace XOS::Memberlist::Detail {

using namespace std::chrono_literals;

namespace {

// Limits for pending caller work and node-name and metadata fields.
constexpr std::size_t kMaxSeedCount = 128;
constexpr std::size_t kMaxMetadata  = 512;
constexpr std::size_t kMaxName      = 4096;

/**
 * @brief Clamps externally supplied deadlines to a safe duration.
 * @param now Monotonic time when the operation was submitted.
 * @param timeout Requested timeout.
 * @param fallback Timeout used when zero is supplied.
 * @return Deadline within the representable scheduler bounds.
 */
Clock::time_point Deadline(
    Clock::time_point         now,
    std::chrono::milliseconds timeout,
    std::chrono::milliseconds fallback) {
    return now + std::clamp(
                     timeout == 0ms ? fallback : timeout,
                     0ms,
                     std::chrono::duration_cast<std::chrono::milliseconds>(24h * 7));
}

/**
 * @brief Checks the fields needed to send to an endpoint.
 * @param config Local name requirements.
 * @param endpoint Remote endpoint.
 * @param name Remote node name.
 * @return True when the endpoint and name satisfy transport requirements.
 */
bool IsTarget(const Config& config, const Address& endpoint, std::string_view name) {
    return (endpoint.size_ == 4 || endpoint.size_ == 16) && endpoint.port_ != 0 &&
           name.size() <= kMaxName && (!config.require_node_names_ || !name.empty());
}

}

/**
 * @brief Installs the node advertisement and initializes staggered periodic tasks.
 * @param config Configuration copied into the node.
 * @param transport Owned native or host transport.
 */
Engine::Engine(const Config& config, std::unique_ptr<Transport>&& transport)
    : config_(config), transport_(std::move(transport)), random_(std::random_device{}()) {
    const auto now     = Clock::now();
    const auto stagger = [&](std::chrono::milliseconds interval) {
        if (interval.count() == 0) {
            return Clock::time_point::max();
        }
        std::uniform_int_distribution<long long> delay(0, interval.count() - 1);
        return now + std::chrono::milliseconds(delay(random_));
    };
    next_gossip_    = stagger(config_.gossip_interval_);
    next_push_pull_ = stagger(config_.push_pull_interval_);
    next_probe_     = stagger(config_.probe_interval_);

    // A local peer starts at incarnation one and advertises the actual bound address.
    Node node;
    node.name_        = config_.name_;
    node.address_     = transport_->LocalAddress();
    node.metadata_    = config_.metadata_;
    node.versions_[2] = config_.protocol_version_;
    std::copy(
        config_.delegate_versions_.begin(),
        config_.delegate_versions_.end(),
        node.versions_.begin() + 3);
    node.incarnation_ = 1;
    members_.emplace(node.name_, MemberRecord{node, now, {}, {}, 0});
    Emit({EventKind::JOIN, node, {}, {}, false});
    WireMessage message{};
    message.type_ = MessageType::ALIVE;
    message.node_ = std::move(node);
    Queue(message, config_.name_);
}

/**
 * @brief Launches the optional native polling worker.
 * @return Zero after startup, or a failure when stopped or unsupported.
 */
std::error_code Engine::Start() {
    std::scoped_lock lifecycle(worker_mutex_);
    {
        std::scoped_lock lock(mutex_);
        if (stopped_) {
            return std::make_error_code(std::errc::operation_canceled);
        }
        if (attached_) {
            return {};
        }
    }
    return AttachWorker(*this);
}

/**
 * @brief Unregisters the node and resolves remaining operations before releasing its transport.
 */
void Engine::Shutdown() {
    std::scoped_lock lifecycle(worker_mutex_);
    if (attached_) {
        DetachWorker(*this);
    }
    std::scoped_lock lock(mutex_);
    attached_ = false;
    worker_handle_.reset();
    stopped_ = true;
    for (auto& [id, stream] : streams_) {
        CompleteError(stream.completion_, std::errc::operation_canceled);
    }
    for (auto& [id, probe] : probes_) {
        CompleteError(probe.completion_, std::errc::operation_canceled);
    }
    for (auto& broadcast : broadcasts_) {
        CompleteError(broadcast.completion_, std::errc::operation_canceled);
    }
    streams_.clear();
    probes_.clear();
    broadcasts_.clear();
    transport_.reset();
}

/**
 * @brief Checks whether the shared worker owns this node's polling.
 * @return True after registration and until shutdown.
 */
bool Engine::HasWorker() const noexcept {
    return attached_;
}

/**
 * @brief Finds the next required wakeup without spinning on disabled timers.
 * @param now Monotonic time just after the most recent poll.
 * @return Milliseconds until a deadline or periodic housekeeping.
 */
std::chrono::milliseconds Engine::NextDelay(Clock::time_point now) const {
    auto       next    = now + 1s;
    const auto include = [&](Clock::time_point time) { next = std::min(next, time); };
    if (!broadcasts_.empty()) {
        include(next_gossip_);
    }
    if (!left_) {
        include(next_probe_);
        include(next_push_pull_);
    }
    for (const auto& [id, probe] : probes_) {
        include(probe.deadline_);
        if (!probe.indirect_) {
            include(probe.direct_until_);
        }
    }
    for (const auto& [id, stream] : streams_) {
        include(stream.deadline_);
    }
    for (const auto& [name, record] : members_) {
        if (record.node_.state_ == State::SUSPECT) {
            include(record.deadline_);
        }
    }
    for (const auto& broadcast : broadcasts_) {
        if (broadcast.completion_) {
            include(broadcast.completion_->deadline_);
        }
    }
    return std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(next - now));
}

/**
 * @brief Processes available I/O before expiring protocol timers.
 * @param now Time at which the poll began.
 */
void Engine::Tick(Clock::time_point now) {
    if (stopped_) {
        return;
    }

    // Process already delivered ACKs before concluding that their timers expired.
    for (auto& packet : transport_->Poll(now)) {
        HandlePacket(std::move(packet), now);
    }
    TickStreams(now);
    TickProbes(now);
    TickMembership(now);
    TickGossip(now);
    for (auto& entry : broadcasts_) {
        if (entry.completion_ && now >= entry.completion_->deadline_) {
            CompleteError(entry.completion_, std::errc::timed_out);
            entry.completion_.reset();
        }
    }
}

/**
 * @brief Starts one outbound state exchange per seed and aggregates their results.
 * @param seeds Known cluster endpoints.
 * @param name Named seed, used by transports configured to require node names.
 * @param timeout Overall limit for the batch, or zero for the TCP default.
 * @return Future ready after all seeds complete.
 */
std::future<Result> Engine::Join(
    std::span<const Address>  seeds,
    std::string_view          name,
    std::chrono::milliseconds timeout) {
    auto completion = std::make_shared<Completion>();
    auto future     = completion->promise_.get_future();
    if (left_ || stopped_ || seeds.size() > kMaxSeedCount || timeout.count() < 0) {
        CompleteError(
            completion,
            stopped_ || left_ ? std::errc::operation_canceled : std::errc::invalid_argument);
        return future;
    }
    if (seeds.empty()) {
        CompleteError(completion, {});
        return future;
    }

    const auto now         = Clock::now();
    completion->remaining_ = seeds.size();
    completion->deadline_  = Deadline(now, timeout, config_.tcp_timeout_);
    const auto message     = Snapshot(true);
    for (const auto& seed : seeds) {
        std::error_code error;
        if (!IsTarget(config_, seed, name)) {
            CompleteJoin(completion, std::make_error_code(std::errc::invalid_argument));
        } else if (Dial(seed, message, completion->deadline_, completion, &error) == 0) {
            CompleteJoin(completion, error);
        }
    }
    return future;
}

/**
 * @brief Changes the local state to LEFT and queues its notification.
 * @param timeout Maximum time for dissemination, or zero for the TCP default.
 * @return Future for dissemination or failure.
 */
std::future<Result> Engine::Leave(std::chrono::milliseconds timeout) {
    auto completion = std::make_shared<Completion>();
    auto future     = completion->promise_.get_future();
    if (stopped_ || timeout.count() < 0) {
        CompleteError(
            completion, stopped_ ? std::errc::operation_canceled : std::errc::invalid_argument);
        return future;
    }
    if (left_) {
        CompleteError(completion, {});
        return future;
    }

    const auto now        = Clock::now();
    completion->deadline_ = Deadline(now, timeout, config_.tcp_timeout_);
    left_                 = true;
    auto& self            = Self();
    self.node_.state_     = State::LEFT;
    self.changed_         = now;
    WireMessage message{};
    message.type_ = MessageType::DEAD;
    message.node_ = self.node_;
    message.from_ = config_.name_;
    if (HasOtherMembers()) {
        Queue(message, config_.name_, completion);
        next_gossip_ = now;
    } else {
        Queue(message, config_.name_);
        CompleteError(completion, {});
    }
    Emit({EventKind::LEAVE, self.node_, {}, {}, false});
    return future;
}

/**
 * @brief Increments the local incarnation and queues updated metadata.
 * @param metadata New application metadata.
 * @param timeout Time available to send the notification.
 * @return Future resolved when the update is sent.
 */
std::future<Result> Engine::Update(
    std::span<const std::uint8_t> metadata,
    std::chrono::milliseconds     timeout) {
    auto completion = std::make_shared<Completion>();
    auto future     = completion->promise_.get_future();
    if (left_ || stopped_ || metadata.size() > kMaxMetadata || timeout.count() < 0) {
        CompleteError(
            completion,
            stopped_ || left_ ? std::errc::operation_canceled : std::errc::invalid_argument);
        return future;
    }

    completion->deadline_ = Deadline(Clock::now(), timeout, config_.tcp_timeout_);
    auto& local           = Self().node_;
    if (local.incarnation_ == std::numeric_limits<std::uint32_t>::max()) {
        CompleteError(completion, std::errc::value_too_large);
        return future;
    }
    const bool changed = !std::ranges::equal(metadata, local.metadata_);
    local.metadata_.assign(metadata.begin(), metadata.end());
    ++local.incarnation_;
    WireMessage message{};
    message.type_ = MessageType::ALIVE;
    message.node_ = local;
    if (HasOtherMembers()) {
        Queue(message, config_.name_, completion);
    } else {
        Queue(message, config_.name_);
        CompleteError(completion, {});
    }
    if (changed) {
        Emit({EventKind::UPDATE, local, {}, {}, false});
    }
    return future;
}

/**
 * @brief Begins an application-level direct UDP ping.
 * @param target Remote endpoint.
 * @param name Expected node name, when known.
 * @param timeout Maximum time to wait for an ACK.
 * @return Future for measured round-trip and application bytes.
 */
std::future<Result>
Engine::Ping(const Address& target, std::string_view name, std::chrono::milliseconds timeout) {
    auto completion = std::make_shared<Completion>();
    auto future     = completion->promise_.get_future();
    if (stopped_ || !IsTarget(config_, target, name) || timeout.count() < 0 ||
        probes_.size() >= 1024) {
        CompleteError(
            completion, stopped_ ? std::errc::operation_canceled : std::errc::invalid_argument);
        return future;
    }

    const auto now        = Clock::now();
    completion->deadline_ = Deadline(now, timeout, config_.probe_timeout_);
    Node node;
    node.address_    = target;
    node.name_       = name;
    const auto error = BeginProbe(node, now, completion->deadline_, completion);
    if (error) {
        Result result;
        result.error_ = error;
        Complete(completion, std::move(result));
    }
    return future;
}

/**
 * @brief Starts writing a user message through TCP.
 * @param target Remote numeric endpoint.
 * @param name Remote name, if known.
 * @param bytes User payload.
 * @param timeout Time for connect and write.
 * @return Future for the write outcome.
 */
std::future<Result> Engine::SendReliable(
    const Address&                target,
    std::string_view              name,
    std::span<const std::uint8_t> bytes,
    std::chrono::milliseconds     timeout) {
    auto completion = std::make_shared<Completion>();
    auto future     = completion->promise_.get_future();
    if (stopped_ || !IsTarget(config_, target, name) || bytes.size() > kMaxStreamBytes - 32 ||
        timeout.count() < 0) {
        CompleteError(
            completion, stopped_ ? std::errc::operation_canceled : std::errc::invalid_argument);
        return future;
    }

    completion->deadline_ = Deadline(Clock::now(), timeout, config_.tcp_timeout_);
    WireMessage message{};
    message.type_ = MessageType::USER;
    message.bytes_.assign(bytes.begin(), bytes.end());
    Result result;
    if (Dial(target, message, completion->deadline_, completion, &result.error_) == 0) {
        Complete(completion, std::move(result));
    }
    return future;
}

/**
 * @brief Resolves an active member and starts a nonblocking TCP write.
 * @param name Known member name.
 * @param bytes Application data.
 * @param timeout Connect and write deadline.
 * @return Completion for the write, or a ready endpoint lookup error.
 */
std::future<Result> Engine::SendNamed(
    std::string_view              name,
    std::span<const std::uint8_t> bytes,
    std::chrono::milliseconds     timeout) {
    const auto peer = members_.find(name);
    if (peer != members_.end() && (peer->second.node_.state_ == State::ALIVE ||
                                   peer->second.node_.state_ == State::SUSPECT)) {
        return SendReliable(peer->second.node_.address_, name, bytes, timeout);
    }
    std::promise<Result> completion;
    auto                 future = completion.get_future();
    Result               result;
    result.error_ = std::make_error_code(
        stopped_ ? std::errc::operation_canceled : std::errc::no_such_device_or_address);
    completion.set_value(std::move(result));
    return future;
}

/**
 * @brief Sends one application datagram.
 * @param target Remote numeric endpoint.
 * @param name Remote name, if known.
 * @param bytes Payload borrowed for the duration of this call.
 * @return Error from validation or from the transport.
 */
std::error_code Engine::SendBestEffort(
    const Address&                target,
    std::string_view              name,
    std::span<const std::uint8_t> bytes) {
    if (stopped_) {
        return std::make_error_code(std::errc::operation_canceled);
    }
    if (!IsTarget(config_, target, name)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (bytes.size() >= config_.udp_buffer_size_) {
        return std::make_error_code(std::errc::message_size);
    }

    WireMessage message{};
    message.type_ = MessageType::USER;
    message.bytes_.assign(bytes.begin(), bytes.end());
    return SendPacket(target, message, false);
}

/**
 * @brief Queues an application datagram for epidemic transmission.
 * @param bytes User payload.
 * @return Zero if the payload was queued.
 */
std::error_code Engine::Broadcast(std::span<const std::uint8_t> bytes) {
    if (stopped_ || left_) {
        return std::make_error_code(std::errc::operation_canceled);
    }
    const auto encryption = config_.keys_.empty() || !config_.verify_outgoing_ ? 0 : 45;
    const auto framing    = 10 + config_.label_.size() + encryption;
    if (bytes.size() + framing >= config_.udp_buffer_size_) {
        return std::make_error_code(std::errc::message_size);
    }
    WireMessage message{};
    message.type_ = MessageType::USER;
    message.bytes_.assign(bytes.begin(), bytes.end());
    Queue(message, {});
    return {};
}

/**
 * @brief Obtains the writable record for the local node.
 * @return Record kept for the lifetime of the engine.
 */
MemberRecord& Engine::Self() {
    return members_.at(config_.name_);
}

/**
 * @brief Obtains a read-only view of the local node record.
 * @return Record kept for the lifetime of the engine.
 */
const MemberRecord& Engine::Self() const {
    return members_.at(config_.name_);
}

/**
 * @brief Resolves one completion and marks it finished before setting the promise.
 * @param completion Operation state, possibly absent.
 * @param result Final status and result data.
 */
void Engine::Complete(const std::shared_ptr<Completion>& completion, Result&& result) {
    if (completion && !completion->finished_) {
        completion->finished_ = true;
        completion->promise_.set_value(std::move(result));
    }
}

/**
 * @brief Reports one seed exchange to its shared join operation.
 * @param completion Batch completion, possibly absent for periodic push/pull.
 * @param error Zero on exchange success.
 */
void Engine::CompleteJoin(
    const std::shared_ptr<Completion>& completion,
    const std::error_code&             error) {
    if (!completion || completion->finished_) {
        return;
    }
    if (!error) {
        ++completion->result_.joined_;
    } else {
        completion->result_.error_ = error;
    }
    if (--completion->remaining_ == 0) {
        if (completion->result_.joined_ != 0) {
            completion->result_.error_.clear();
        }
        Complete(completion, std::move(completion->result_));
    }
}

/**
 * @brief Completes one operation with an error code only.
 * @param completion Associated operation, if any.
 * @param error Status to deliver. Zero represents success.
 */
void Engine::CompleteError(const std::shared_ptr<Completion>& completion, std::errc error) {
    Result result;
    if (error != std::errc{}) {
        result.error_ = std::make_error_code(error);
    }
    Complete(completion, std::move(result));
}

}
