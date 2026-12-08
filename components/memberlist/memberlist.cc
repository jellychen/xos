/**
 * @file memberlist.cc
 * @brief Thread-safe public entry points for native and host-driven memberlist nodes.
 */

#include "memberlist.h"
#include "engine.h"
#include "worker.h"
#include "backend/entropy.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace XOS::Memberlist {

using namespace std::chrono_literals;

namespace {

/**
 * @brief Checks key widths and the maximum retained key count.
 * @param keys Candidate keyring.
 * @return True when every key uses a valid AES width.
 */
bool AreKeysValid(std::span<const Bytes> keys) {
    return keys.size() <= 32 && std::ranges::all_of(keys, [](const auto& key) {
               return key.size() == 16 || key.size() == 24 || key.size() == 32;
           });
}

/**
 * @brief Verifies that outbound encryption has a working random source.
 * @param config Local random provider and outbound verification policy.
 * @param keys Proposed keyring.
 * @return True when no encryption is needed or random bytes are available.
 */
bool CanEncrypt(const Config& config, std::span<const Bytes> keys) {
    if (keys.empty() || !config.verify_outgoing_) {
        return true;
    }
    std::array<std::uint8_t, 12> seed{};
    return config.random_bytes_ ? config.random_bytes_(seed) : Detail::FillEntropy(seed);
}

/**
 * @brief Validates cluster configuration before acquiring any resources.
 * @param config Settings intended for a new node.
 * @return True when configuration fits the protocol and timer limits.
 */
bool IsValidConfig(const Config& config) {
    // Bound timer multipliers and durations before adding them to steady clock values.
    const auto durationValid = [](auto duration) { return duration >= 0ms && duration <= 24h; };
    const auto countValid    = [](unsigned count) { return count <= 255; };
    return AreKeysValid(config.keys_) && !config.name_.empty() && config.name_.size() <= 4096 &&
           config.metadata_.size() <= 512 && config.label_.size() <= 255 &&
           config.local_state_.size() <= Detail::kMaxStreamBytes - 1024 &&
           config.udp_buffer_size_ >= 256 && config.udp_buffer_size_ <= 65507 &&
           config.ack_payload_.size() <= config.udp_buffer_size_ - 64 &&
           config.protocol_version_ >= 1 && config.protocol_version_ <= 5 &&
           config.delegate_versions_[0] <= config.delegate_versions_[2] &&
           config.delegate_versions_[2] <= config.delegate_versions_[1] &&
           config.tcp_timeout_ > 0ms && durationValid(config.tcp_timeout_) &&
           config.probe_timeout_ > 0ms && durationValid(config.probe_timeout_) &&
           durationValid(config.probe_interval_) && durationValid(config.gossip_interval_) &&
           durationValid(config.push_pull_interval_) &&
           durationValid(config.gossip_to_dead_time_) &&
           durationValid(config.dead_node_reclaim_time_) && countValid(config.indirect_checks_) &&
           countValid(config.gossip_nodes_) && config.retransmit_multiplier_ > 0 &&
           countValid(config.retransmit_multiplier_) && config.suspicion_multiplier_ > 0 &&
           config.suspicion_multiplier_ <= 32 && config.suspicion_max_multiplier_ > 0 &&
           config.suspicion_max_multiplier_ <= 32 && config.awareness_max_multiplier_ > 0 &&
           config.awareness_max_multiplier_ <= 32 && config.broadcast_limit_ > 0 &&
           config.broadcast_limit_ <= 65536 && config.event_limit_ <= 65536;
}

/**
 * @brief Splits a user-facing seed into a DNS host and decimal port.
 * @param seed Hostname, IPv4 address, or bracketed IPv6 endpoint.
 * @param host Output view of the hostname or literal.
 * @param port Output port, initialized to the default memberlist port.
 * @return True when all supplied fields are valid.
 */
bool ParseSeed(std::string_view seed, std::string_view& host, std::uint16_t& port) {
    // Unbracketed literals with multiple colons use the default port.
    std::string_view portText;
    bool             hasPort = false;
    if (seed.starts_with('[')) {
        const auto closing = seed.find(']');
        if (closing == std::string_view::npos) {
            return false;
        }
        host              = seed.substr(1, closing - 1);
        const auto suffix = seed.substr(closing + 1);
        if (!suffix.empty()) {
            if (!suffix.starts_with(':')) {
                return false;
            }
            hasPort  = true;
            portText = suffix.substr(1);
        }
    } else {
        const auto colon = seed.find(':');
        hasPort =
            colon != std::string_view::npos && seed.find(':', colon + 1) == std::string_view::npos;
        host = hasPort ? seed.substr(0, colon) : seed;
        if (hasPort) {
            portText = seed.substr(colon + 1);
        }
    }
    if (host.empty() || host.find(char(0)) != std::string_view::npos) {
        return false;
    }
    if (!hasPort) {
        return true;
    }
    if (portText.empty()) {
        return false;
    }
    const auto result = std::from_chars(portText.data(), portText.data() + portText.size(), port);
    return result.ec == std::errc{} && result.ptr == portText.data() + portText.size() && port > 0;
}

/**
 * @brief Tests whether a retained member is still participating.
 * @param record Membership record.
 * @return True for alive or suspected members.
 */
bool IsMember(const Detail::MemberRecord& record) {
    return record.node_.state_ == State::ALIVE || record.node_.state_ == State::SUSPECT;
}

}

/**
 * @brief Creates and optionally joins a node with no background startup.
 * @param name Local member name.
 * @param seed Seed to contact or an empty value to start a new cluster.
 * @param port Fixed or system-assigned local port.
 * @return Open node or the detailed error returned by creation or join.
 */
OpenResult Memberlist::Open(std::string_view name, std::string_view seed, std::uint16_t port) {
    std::error_code error;
    auto            config = Config::DefaultLANConfig(name);
    config.bind_.port_     = port;
    auto node              = Create(config, error);
    if (node && !seed.empty()) {
        auto joined = node->Join(seed);
        if (!joined) {
            return {{}, joined.error_};
        }
    }
    return {std::move(node), error};
}

/**
 * @brief Creates a native node from the LAN preset.
 * @param name Unique cluster name.
 * @param error Reports socket or configuration errors.
 * @return Configured cluster node on success.
 */
std::unique_ptr<Memberlist> Memberlist::Create(std::string_view name, std::error_code& error) {
    return Create(Config::DefaultLANConfig(name), error);
}

/**
 * @brief Opens the native network backend and initializes local membership.
 * @param config Socket and cluster settings.
 * @param error Output failure code.
 * @return A configured node, or null on error.
 */
std::unique_ptr<Memberlist> Memberlist::Create(const Config& config, std::error_code& error) {
    if (!IsValidConfig(config) || (config.advertise_.size_ != 0 && config.advertise_.size_ != 4 &&
                                   config.advertise_.size_ != 16)) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    auto transport =
        CreateNativeTransport(config.bind_, config.advertise_, config.tcp_timeout_, error);
    if (!transport) {
        return {};
    }
    auto node = Create(config, std::move(transport), error);
    if (node) {
        node->engine_->automatic_worker_ = true;
    }
    return node;
}

/**
 * @brief Initializes cluster membership on a provided backend.
 * @param config Memberlist engine settings.
 * @param transport Ownership of the backend transfers on success.
 * @param error Output failure code.
 * @return A configured node, or null on invalid options.
 */
std::unique_ptr<Memberlist> Memberlist::Create(
    const Config&                config,
    std::unique_ptr<Transport>&& transport,
    std::error_code&             error) {
    if (!transport || !IsValidConfig(config)) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    const auto address = transport->LocalAddress();
    if ((address.size_ != 4 && address.size_ != 16) || address.port_ == 0 ||
        std::all_of(address.ip_.begin(), address.ip_.begin() + address.size_, [](auto byte) {
            return byte == 0;
        })) {
        error = std::make_error_code(std::errc::address_not_available);
        return {};
    }

    // Detect an unavailable randomness backend before advertising an encrypted node.
    if (!CanEncrypt(config, config.keys_)) {
        error = std::make_error_code(std::errc::operation_not_supported);
        return {};
    }
    error.clear();
    return std::unique_ptr<Memberlist>(
        new Memberlist(std::make_unique<Detail::Engine>(config, std::move(transport))));
}

/**
 * @brief Stores the initialized protocol state.
 * @param engine Owned node state with an open transport.
 */
Memberlist::Memberlist(std::unique_ptr<Detail::Engine>&& engine) : engine_(std::move(engine)) {
}

/**
 * @brief Ensures the background worker has stopped before engine destruction.
 */
Memberlist::~Memberlist() {
    engine_->Shutdown();
}

/**
 * @brief Registers this node with the shared I/O worker.
 * @return Startup or capability error.
 */
std::error_code Memberlist::Start() {
    return engine_->Start();
}

/**
 * @brief Advances I/O and timers with a monotonic clock reading.
 */
void Memberlist::Poll() {
    {
        std::scoped_lock lock(engine_->mutex_);
        if (!engine_->stopped_ && !engine_->HasWorker()) {
            engine_->Tick(Clock::now());
        }
    }
    DispatchCallbacks();
}

/**
 * @brief Leaves the cluster and then shuts down local I/O.
 * @param timeout Time to wait for dissemination.
 * @return The departure result.
 */
Result Memberlist::Close(std::chrono::milliseconds timeout) {
    auto result = Leave(timeout);
    Shutdown();
    return result;
}

/**
 * @brief Cancels pending work, unregisters I/O, and dispatches completed callbacks.
 */
void Memberlist::Shutdown() {
    engine_->Shutdown();
    DispatchCallbacks();
}

/**
 * @brief Starts a user operation, activating the shared worker on demand.
 * @param background Whether the operation may activate background I/O.
 * @param action Operation submitter evaluated with the engine locked.
 * @return Operation future, or a ready error on worker startup failure.
 */
template <typename Action>
std::future<Result> Memberlist::Submit(bool background, Action&& action) {
    if (background && engine_->automatic_worker_) {
        if (const auto error = engine_->Start()) {
            std::promise<Result> failure;
            auto                 future = failure.get_future();
            Result               result;
            result.error_ = error;
            failure.set_value(std::move(result));
            return future;
        }
    }
    std::scoped_lock lock(engine_->mutex_);
    auto             future = action(*engine_);
    Detail::NotifyWorker(*engine_);
    return future;
}

/**
 * @brief Waits for an operation while driving local I/O.
 * @param future Pending operation whose result is consumed.
 * @return The operation result, or would-block on a single-threaded host.
 */
Result Memberlist::Wait(std::future<Result>&& future) {
    while (future.wait_for(0ms) != std::future_status::ready) {
        Poll();
#if defined(__EMSCRIPTEN__) || defined(__wasi__)
        // Host events cannot run while a single-threaded module is blocking.
        if (future.wait_for(0ms) != std::future_status::ready) {
            Result result;
            result.error_ = std::make_error_code(std::errc::operation_would_block);
            return result;
        }
#else
        if (future.wait_for(5ms) == std::future_status::ready) {
            break;
        }
#endif
    }
    return future.get();
}

/**
 * @brief Resolves a seed and initiates a blocking join.
 * @param seed Hostname or numeric address, optionally with a port.
 * @param timeout Time to wait for established TCP exchanges after DNS succeeds.
 * @return Join result, or a parsing or resolution error.
 */
Result Memberlist::Join(std::string_view seed, std::chrono::milliseconds timeout) {
    // Keep DNS in this convenience entry point so async TCP calls never block on a resolver.
    std::string_view host;
    std::uint16_t    port = 7946;
    Result           result;
    if (!ParseSeed(seed, host, port)) {
        result.error_ = std::make_error_code(std::errc::invalid_argument);
        return result;
    }
    const auto endpoints = Resolve(host, port, result.error_);
    if (result.error_) {
        return result;
    }
    return Join(endpoints, timeout);
}

/**
 * @brief Starts a single numeric TCP seed exchange.
 * @param seed Resolved seed endpoint.
 * @param timeout Overall deadline.
 * @return Future for the join.
 */
std::future<Result> Memberlist::JoinAsync(const Address& seed, std::chrono::milliseconds timeout) {
    return JoinAsync(seed, std::string_view{}, timeout);
}

/**
 * @brief Joins the given cluster seeds synchronously.
 * @param seeds Numeric addresses of known cluster nodes.
 * @param timeout Deadline for seed exchanges.
 * @return Join completion and successful seed count.
 */
Result Memberlist::Join(std::span<const Address> seeds, std::chrono::milliseconds timeout) {
    return Wait(Submit(false, [&](auto& engine) { return engine.Join(seeds, {}, timeout); }));
}

/**
 * @brief Starts multiple TCP seed exchanges.
 * @param seeds Numeric addresses of known cluster nodes.
 * @param timeout Deadline for seed exchanges.
 * @return Future for the aggregate join.
 */
std::future<Result> Memberlist::JoinAsync(
    std::span<const Address>  seeds,
    std::chrono::milliseconds timeout) {
    return Submit(true, [&](auto& engine) { return engine.Join(seeds, {}, timeout); });
}

/**
 * @brief Joins one seed whose cluster name is known.
 * @param endpoint Numeric seed endpoint.
 * @param name Known name of the seed.
 * @param timeout Time to wait for a response.
 * @return Future for the seed exchange.
 */
std::future<Result> Memberlist::JoinAsync(
    const Address&            endpoint,
    std::string_view          name,
    std::chrono::milliseconds timeout) {
    return Submit(true, [&](auto& engine) { return engine.Join({&endpoint, 1}, name, timeout); });
}

/**
 * @brief Announces departure and waits for dissemination.
 * @param timeout Maximum time to wait.
 * @return Leave completion.
 */
Result Memberlist::Leave(std::chrono::milliseconds timeout) {
    return Wait(Submit(false, [&](auto& engine) { return engine.Leave(timeout); }));
}

/**
 * @brief Queues the local departure and returns without waiting.
 * @param timeout Maximum time for dissemination.
 * @return Future for the leave broadcast.
 */
std::future<Result> Memberlist::LeaveAsync(std::chrono::milliseconds timeout) {
    return Submit(true, [&](auto& engine) { return engine.Leave(timeout); });
}

/**
 * @brief Waits for a remote UDP acknowledgement.
 * @param endpoint Numeric peer endpoint.
 * @param name Expected name of the peer.
 * @param timeout Time to wait for the ACK.
 * @return Measured round-trip and optional acknowledgement bytes.
 */
Result Memberlist::Ping(
    const Address&            endpoint,
    std::string_view          name,
    std::chrono::milliseconds timeout) {
    return Wait(Submit(false, [&](auto& engine) { return engine.Ping(endpoint, name, timeout); }));
}

/**
 * @brief Sends a UDP ping and returns its pending operation.
 * @param endpoint Numeric peer endpoint.
 * @param name Expected peer name.
 * @param timeout Time to wait for the ACK.
 * @return Future for the resulting ping.
 */
std::future<Result> Memberlist::PingAsync(
    const Address&            endpoint,
    std::string_view          name,
    std::chrono::milliseconds timeout) {
    return Submit(true, [&](auto& engine) { return engine.Ping(endpoint, name, timeout); });
}

/**
 * @brief Sends an unnamed application datagram immediately.
 * @param endpoint Numeric peer endpoint.
 * @param payload Borrowed bytes valid until return.
 * @return Send status.
 */
std::error_code Memberlist::SendBestEffort(
    const Address&                endpoint,
    std::span<const std::uint8_t> payload) {
    return SendBestEffort(endpoint, {}, payload);
}

/**
 * @brief Sends a datagram to a known peer name.
 * @param endpoint Numeric remote UDP endpoint.
 * @param name Name used when address policy requires it.
 * @param payload Borrowed bytes.
 * @return Send status.
 */
std::error_code Memberlist::SendBestEffort(
    const Address&                endpoint,
    std::string_view              name,
    std::span<const std::uint8_t> payload) {
    std::scoped_lock lock(engine_->mutex_);
    return engine_->SendBestEffort(endpoint, name, payload);
}

/**
 * @brief Sends reliable application bytes using the member table.
 * @param name Known peer name.
 * @param payload Application bytes.
 * @param timeout Connection and write deadline.
 * @return TCP write completion.
 */
Result Memberlist::Send(
    std::string_view              name,
    std::span<const std::uint8_t> payload,
    std::chrono::milliseconds     timeout) {
    return Wait(
        Submit(false, [&](auto& engine) { return engine.SendNamed(name, payload, timeout); }));
}

/**
 * @brief Resolves a member name locally and starts a nonblocking write.
 * @param name Known peer name.
 * @param payload Bytes to send.
 * @param timeout Deadline for the requested stream.
 * @return Future for the transport result.
 */
std::future<Result> Memberlist::SendAsync(
    std::string_view              name,
    std::span<const std::uint8_t> payload,
    std::chrono::milliseconds     timeout) {
    return Submit(true, [&](auto& engine) { return engine.SendNamed(name, payload, timeout); });
}

/**
 * @brief Writes an application message to the remote TCP transport.
 * @param endpoint Numeric remote TCP endpoint.
 * @param payload Application bytes.
 * @param timeout Deadline for connect and write.
 * @return TCP write completion.
 */
Result Memberlist::SendReliable(
    const Address&                endpoint,
    std::span<const std::uint8_t> payload,
    std::chrono::milliseconds     timeout) {
    return Wait(Submit(
        false, [&](auto& engine) { return engine.SendReliable(endpoint, {}, payload, timeout); }));
}

/**
 * @brief Starts a TCP send to an unnamed endpoint.
 * @param endpoint Numeric remote TCP endpoint.
 * @param payload Bytes copied into the pending send.
 * @param timeout Deadline for connect and write.
 * @return Future completed after local write or failure.
 */
std::future<Result> Memberlist::SendReliableAsync(
    const Address&                endpoint,
    std::span<const std::uint8_t> payload,
    std::chrono::milliseconds     timeout) {
    return SendReliableAsync(endpoint, {}, payload, timeout);
}

/**
 * @brief Queues an asynchronous TCP send to a named endpoint.
 * @param endpoint Numeric remote TCP endpoint.
 * @param name Name used when address policy requires it.
 * @param payload Application bytes copied into the outgoing frame.
 * @param timeout Deadline for connect and write.
 * @return Pending completion of the local TCP write.
 */
std::future<Result> Memberlist::SendReliableAsync(
    const Address&                endpoint,
    std::string_view              name,
    std::span<const std::uint8_t> payload,
    std::chrono::milliseconds     timeout) {
    return Submit(
        true, [&](auto& engine) { return engine.SendReliable(endpoint, name, payload, timeout); });
}

/**
 * @brief Changes local metadata and waits for gossip.
 * @param metadata New advertised metadata.
 * @param timeout Maximum time for queued transmissions.
 * @return Update completion.
 */
Result Memberlist::UpdateNode(
    std::span<const std::uint8_t> metadata,
    std::chrono::milliseconds     timeout) {
    return Wait(Submit(false, [&](auto& engine) { return engine.Update(metadata, timeout); }));
}

/**
 * @brief Queues an updated local alive advertisement.
 * @param metadata New metadata copied into the local state.
 * @param timeout Maximum time to contact other peers.
 * @return Future for sending the update.
 */
std::future<Result> Memberlist::UpdateNodeAsync(
    std::span<const std::uint8_t> metadata,
    std::chrono::milliseconds     timeout) {
    return Submit(true, [&](auto& engine) { return engine.Update(metadata, timeout); });
}

/**
 * @brief Queues a user message for gossip.
 * @param payload New user broadcast, copied during the call.
 * @return Enqueue status.
 */
std::error_code Memberlist::Broadcast(std::span<const std::uint8_t> payload) {
    std::scoped_lock lock(engine_->mutex_);
    auto             result = engine_->Broadcast(payload);
    Detail::NotifyWorker(*engine_);
    return result;
}

/**
 * @brief Registers a callback for a pending future.
 * @param future Operation whose result the callback will consume.
 * @param callback Callback to invoke from Poll or explicit Shutdown.
 */
void Memberlist::OnComplete(std::future<Result>&& future, CompletionCallback&& callback) {
    if (future.valid() && callback) {
        std::scoped_lock lock(callbacks_mutex_);
        callbacks_.emplace_back(std::move(future), std::move(callback));
    }
}

/**
 * @brief Invokes ready completions without holding either mutex during application code.
 */
void Memberlist::DispatchCallbacks() {
    while (true) {
        std::pair<std::future<Result>, CompletionCallback> completion;
        {
            std::scoped_lock lock(callbacks_mutex_);
            auto             ready = std::ranges::find_if(callbacks_, [](auto& pending) {
                return pending.first.wait_for(0ms) == std::future_status::ready;
            });
            if (ready == callbacks_.end()) {
                return;
            }
            completion = std::move(*ready);
            callbacks_.erase(ready);
        }
        completion.second(completion.first.get());
    }
}

/**
 * @brief Starts a seed join with a callback.
 * @param seed Numeric peer.
 * @param callback Completion dispatched by Poll.
 * @param timeout Join deadline.
 */
void Memberlist::JoinAsync(
    const Address&            seed,
    CompletionCallback&&      callback,
    std::chrono::milliseconds timeout) {
    OnComplete(JoinAsync(seed, timeout), std::move(callback));
}

/**
 * @brief Queues a named reliable send with a callback.
 * @param name Known member name.
 * @param payload Application bytes.
 * @param callback Completion dispatched by Poll.
 * @param timeout Connect and write deadline.
 */
void Memberlist::SendAsync(
    std::string_view              name,
    std::span<const std::uint8_t> payload,
    CompletionCallback&&          callback,
    std::chrono::milliseconds     timeout) {
    OnComplete(SendAsync(name, payload, timeout), std::move(callback));
}

/**
 * @brief Starts a direct ping with a callback.
 * @param endpoint Remote UDP endpoint.
 * @param name Expected member name.
 * @param callback Completion dispatched by Poll.
 * @param timeout Acknowledgement deadline.
 */
void Memberlist::PingAsync(
    const Address&            endpoint,
    std::string_view          name,
    CompletionCallback&&      callback,
    std::chrono::milliseconds timeout) {
    OnComplete(PingAsync(endpoint, name, timeout), std::move(callback));
}

/**
 * @brief Announces voluntary departure with a callback.
 * @param callback Completion dispatched by Poll.
 * @param timeout Gossip deadline.
 */
void Memberlist::LeaveAsync(CompletionCallback&& callback, std::chrono::milliseconds timeout) {
    OnComplete(LeaveAsync(timeout), std::move(callback));
}

/**
 * @brief Sets the application payload attached to full-state exchanges.
 * @param state Bytes to copy for future exchanges.
 * @return Zero or a space/cancellation error.
 */
std::error_code Memberlist::SetLocalState(std::span<const std::uint8_t> state) {
    std::scoped_lock lock(engine_->mutex_);
    if (engine_->stopped_) {
        return std::make_error_code(std::errc::operation_canceled);
    }
    if (state.size() > Detail::kMaxStreamBytes - 1024) {
        return std::make_error_code(std::errc::message_size);
    }
    engine_->config_.local_state_.assign(state.begin(), state.end());
    return {};
}

/**
 * @brief Installs a complete keyring after validating it.
 * @param keys New primary and receive keys.
 * @return Zero or the reason the existing keyring was retained.
 */
std::error_code Memberlist::SetKeys(std::span<const Bytes> keys) {
    std::scoped_lock lock(engine_->mutex_);
    if (engine_->stopped_) {
        return std::make_error_code(std::errc::operation_canceled);
    }
    if (!AreKeysValid(keys)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (!CanEncrypt(engine_->config_, keys)) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    engine_->config_.keys_.assign(keys.begin(), keys.end());
    return {};
}

/**
 * @brief Copies the current local advertisement.
 * @return Snapshot independent of later node activity.
 */
Node Memberlist::LocalNode() const {
    std::scoped_lock lock(engine_->mutex_);
    return engine_->Self().node_;
}

/**
 * @brief Copies records of active membership entries.
 * @return Owned node snapshots.
 */
std::vector<Node> Memberlist::Members() const {
    std::scoped_lock  lock(engine_->mutex_);
    std::vector<Node> nodes;
    for (const auto& [name, record] : engine_->members_) {
        if (IsMember(record)) {
            nodes.push_back(record.node_);
        }
    }
    return nodes;
}

/**
 * @brief Counts active entries without copying metadata.
 * @return Number of alive or suspected nodes.
 */
std::size_t Memberlist::NumMembers() const {
    std::scoped_lock lock(engine_->mutex_);
    return static_cast<std::size_t>(std::ranges::count_if(
        engine_->members_, [](const auto& entry) { return IsMember(entry.second); }));
}

/**
 * @brief Reads the current local-health backoff score.
 * @return Current local health degradation.
 */
unsigned Memberlist::GetHealthScore() const {
    std::scoped_lock lock(engine_->mutex_);
    return engine_->health_;
}

/**
 * @brief Returns the configured outgoing protocol version.
 * @return Version in the supported range.
 */
std::uint8_t Memberlist::ProtocolVersion() const {
    std::scoped_lock lock(engine_->mutex_);
    return engine_->config_.protocol_version_;
}

/**
 * @brief Transfers queued events to the caller.
 * @return Pending notifications in wire receipt or transition order.
 */
std::vector<Event> Memberlist::DrainEvents() {
    std::scoped_lock lock(engine_->mutex_);
    engine_->event_bytes_ = 0;
    return std::exchange(engine_->events_, {});
}

}
