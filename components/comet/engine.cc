/**
 * @file engine.cc
 * @brief Owns the endpoint worker and processes thread-safe application submissions.
 */

#include "engine.h"
#include "backend/uv/uv-error.h"
#include "error.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::Comet::Detail {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Check a bounded monotonic interval.
 * @param duration Interval.
 * @return Validity.
 */
bool ValidDelay(std::chrono::milliseconds duration) {
    return duration > 0ms && duration <= std::chrono::days(365);
}

/**
 * @brief Check network endpoint fields.
 * @param endpoint Address and port.
 * @param listener Whether port zero is permitted.
 * @return True for a valid target.
 */
bool ValidEndpoint(const Endpoint& endpoint, bool listener) {
    return !endpoint.host_.empty() && endpoint.host_.size() <= 1024 &&
           endpoint.host_.find('\0') == std::string::npos && endpoint.shards_ > 0 &&
           endpoint.shards_ <= 256 &&
           std::uint32_t(endpoint.port_) + endpoint.shards_ - 1 <= 65535 &&
           ((listener && endpoint.shards_ == 1) || endpoint.port_ != 0);
}

/**
 * @brief Validate the common transport settings.
 * @param protocol Transport.
 * @param limit Body limit.
 * @return True when both are supported.
 */
bool ValidTransport(TransportProtocol protocol, std::size_t limit) {
    // A valid AUTH includes the session length, at least one session byte and one token byte.
    return (protocol == TransportProtocol::TCP || protocol == TransportProtocol::KCP) &&
           limit >= kNumberSize + 2 && limit <= kMaxPacketBytes;
}

/**
 * @brief Check endpoint state machine edges.
 * @param current Published state.
 * @param next Requested state.
 * @return Whether the transition is legal.
 */
bool CanTransition(State current, State next) noexcept {
    if (current == next) {
        return true;
    }
    if (next == State::STOPPING) {
        return current != State::IDLE && current != State::STOPPED;
    }
    switch (current) {
    case State::IDLE: return next == State::STARTING;
    case State::STARTING:
        return next == State::IDLE || next == State::LISTENING || next == State::CONNECTING ||
               next == State::SELECTING;
    case State::LISTENING:  return false;
    case State::CONNECTING: return next == State::AUTHENTICATING || next == State::DISCONNECTED;
    case State::SELECTING:  return next == State::AUTHENTICATING || next == State::DISCONNECTED;
    case State::AUTHENTICATING:
        return next == State::ONLINE || next == State::CONNECTING || next == State::SELECTING ||
               next == State::DISCONNECTED;
    case State::ONLINE:       return next == State::DISCONNECTED;
    case State::DISCONNECTED: return next == State::RETRY_WAIT;
    case State::RETRY_WAIT:   return next == State::CONNECTING || next == State::SELECTING;
    case State::STOPPING:     return next == State::STOPPED;
    case State::STOPPED:      return false;
    }
    return false;
}

}  // namespace

/**
 * @brief Copy outgoing settings.
 * @param options Client configuration.
 * @param events Observer.
 */
Engine::Engine(const ClientOptions& options, const EventHandler& events)
    : server_(false), client_(options), events_(events) {
    const auto  authLimit  = std::min(kMaxAuthBytes, client_.max_packet_bytes_);
    const auto& candidates = client_.candidates_;
    if (!ValidTransport(client_.transport_, client_.max_packet_bytes_) ||
        client_.session_id_.empty() || client_.verification_.empty() ||
        client_.session_id_.size() > authLimit - kNumberSize ||
        client_.verification_.size() > authLimit - kNumberSize - client_.session_id_.size() ||
        !ValidDelay(client_.connect_timeout_) || !ValidDelay(client_.auth_timeout_) ||
        !ValidDelay(client_.heartbeat_timeout_) || !ValidDelay(client_.hello_timeout_) ||
        (client_.reconnect_delay_ != 0ms && !ValidDelay(client_.reconnect_delay_)) ||
        (client_.shutdown_timeout_ != 0ms && !ValidDelay(client_.shutdown_timeout_)) ||
        candidates.size() > 32 ||
        (candidates.empty() && !ValidEndpoint(client_.endpoint_, false)) ||
        !std::all_of(candidates.begin(), candidates.end(), [](const Endpoint& item) {
            return ValidEndpoint(item, false);
        })) {
        throw std::invalid_argument("invalid Comet client options");
    }
}

/**
 * @brief Copy listener settings.
 * @param options Server configuration.
 * @param events Observer.
 * @param authenticate Optional additional credential validator.
 * @param credentials Shared token registry.
 * @param shard Listener's port offset.
 */
Engine::Engine(
    const ServerOptions&                             options,
    const EventHandler&                              events,
    const Authenticator&                             authenticate,
    const std::shared_ptr<CredentialStore>&          credentials,
    const std::shared_ptr<std::atomic<std::size_t>>& totalOnline,
    std::size_t                                      shard)
    : server_(true),
      server_options_(options),
      events_(events),
      authenticate_(authenticate),
      credentials_(credentials),
      total_online_(totalOnline),
      shard_(shard) {
    if (!ValidTransport(options.transport_, options.max_packet_bytes_) ||
        !ValidEndpoint(options.endpoint_, true) || options.max_connections_ == 0 ||
        options.reserve_connections_ > options.max_connections_ ||
        options.max_peer_queue_bytes_ < 256 || options.max_push_requests_ == 0 ||
        options.max_push_queue_bytes_ == 0 || options.max_passphrases_ == 0 ||
        !ValidDelay(options.auth_timeout_) || !ValidDelay(options.candidate_timeout_) ||
        !ValidDelay(options.ping_interval_) || !ValidDelay(options.pong_timeout_) ||
        !ValidDelay(options.passphrase_ttl_) ||
        (options.shutdown_timeout_ != 0ms && !ValidDelay(options.shutdown_timeout_))) {
        throw std::invalid_argument("invalid Comet server options");
    }
}

/**
 * @brief Start the I/O worker once.
 * @return Thread creation or lifecycle error.
 */
std::error_code Engine::Start() {
    const std::lock_guard lock(mutex_);
    if (GetState() != State::IDLE || !Transition(State::STARTING)) {
        return std::make_error_code(std::errc::operation_in_progress);
    }
    try {
        worker_ = std::thread([self = shared_from_this()] { self->Run(); });
    } catch (const std::system_error& error) {
        Transition(State::IDLE);
        return error.code();
    } catch (const std::bad_alloc&) {
        Transition(State::IDLE);
        return std::make_error_code(std::errc::not_enough_memory);
    }
    return {};
}

/**
 * @brief Atomically stop producer admission and notify the I/O loop.
 */
void Engine::Stop() noexcept {
    const std::lock_guard lock(mutex_);
    if (GetState() != State::IDLE && !IsStopping() && Transition(State::STOPPING)) {
        const auto timeout =
            server_ ? server_options_.shutdown_timeout_ : client_.shutdown_timeout_;
        stop_deadline_ = loop_.Now() + static_cast<std::uint64_t>(timeout.count());
        loop_.Wake();
    }
}

/**
 * @brief Wait for final callbacks, or detach a worker destroying its own API handle.
 */
void Engine::Join() noexcept {
    if (worker_.joinable()) {
        if (worker_.get_id() == std::this_thread::get_id()) {
            notify_.store(false, std::memory_order_relaxed);
            Stop();
            worker_.detach();
        } else {
            Stop();
            worker_.join();
        }
    }
}

/**
 * @brief Query the published state.
 * @return Atomic state snapshot.
 */
State Engine::GetState() const noexcept {
    return state_.load(std::memory_order_acquire);
}

/**
 * @brief Publish a legal transition.
 * @param next Requested state.
 * @return True on success.
 */
bool Engine::Transition(State next) noexcept {
    auto current = GetState();
    while (CanTransition(current, next)) {
        if (current == next ||
            state_.compare_exchange_weak(current, next, std::memory_order_acq_rel)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Detect shutdown without taking a producer lock.
 * @return True while or after stopping.
 */
bool Engine::IsStopping() const noexcept {
    const auto state = GetState();
    return state == State::STOPPING || state == State::STOPPED;
}

/**
 * @brief Return the current number of online sessions.
 * @return Atomic snapshot.
 */
std::size_t Engine::OnlineCount() const noexcept {
    return online_.load(std::memory_order_relaxed);
}

/**
 * @brief Charge the producer queue and publish immutable frame bytes.
 * @param session Target ID, or an empty view for broadcast.
 * @param data Caller-owned application bytes.
 * @param command TEXT or BINARY marker.
 * @param compression Whether to try LZ4.
 * @param completion Called after transport admission.
 * @return Validation, backpressure or lifecycle status.
 */
std::error_code Engine::Push(
    std::string_view   session,
    std::string_view   data,
    Command            command,
    Compression        compression,
    const PushHandler& completion) {
    if (data.size() > server_options_.max_packet_bytes_ || session.size() > kMaxAuthBytes) {
        return std::make_error_code(std::errc::message_size);
    }
    if (compression != Compression::NONE && compression != Compression::LZ4) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const auto charge = data.size() + session.size() + kHeaderSize;
    {
        const std::lock_guard lock(mutex_);
        if (GetState() == State::IDLE || IsStopping()) {
            return std::make_error_code(std::errc::operation_canceled);
        }
        if (pending_pushes_ == server_options_.max_push_requests_ ||
            charge > server_options_.max_push_queue_bytes_ - pending_bytes_) {
            return std::make_error_code(std::errc::no_buffer_space);
        }
        ++pending_pushes_;
        pending_bytes_ += charge;
    }

    // Compression and user callback copies happen outside the producer lock.
    std::error_code result;
    try {
        PushRequest request;
        request.session_    = session;
        request.frame_      = Encode(command, data, compression);
        request.completion_ = completion;
        request.charge_     = charge;
        const std::lock_guard lock(mutex_);
        if (!IsStopping()) {
            const bool wake = pushes_.empty();
            pushes_.push_back(std::move(request));
            if (wake) {
                loop_.Wake();
            }
            return {};
        }
        result = std::make_error_code(std::errc::operation_canceled);
    } catch (const std::bad_alloc&) {
        result = std::make_error_code(std::errc::not_enough_memory);
    } catch (...) {
        result = std::make_error_code(std::errc::invalid_argument);
    }
    {
        const std::lock_guard lock(mutex_);
        --pending_pushes_;
        pending_bytes_ -= charge;
    }
    return result;
}

/**
 * @brief Insert or extend one credential with monotonic expiration.
 * @param passphrase Exact token bytes.
 * @param ttl Lifetime, using the default if zero.
 * @return Registry status.
 */
std::error_code Engine::SetPassphrase(std::string_view passphrase, std::chrono::milliseconds ttl) {
    if (ttl == 0ms) {
        ttl = server_options_.passphrase_ttl_;
    }
    const auto limit = std::min(kMaxAuthBytes, server_options_.max_packet_bytes_);
    if (passphrase.empty() || passphrase.size() >= limit - kNumberSize || !ValidDelay(ttl)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    return credentials_->Set(passphrase, static_cast<std::uint64_t>(ttl.count()));
}

/**
 * @brief Revoke a token.
 * @param passphrase Exact token bytes.
 * @return True if removed.
 */
bool Engine::RemovePassphrase(std::string_view passphrase) noexcept {
    return credentials_->Remove(passphrase);
}

/**
 * @brief Admit one externally requested probe.
 * @return Immediate lifecycle or queue status.
 */
std::error_code Engine::SendHello() {
    const std::lock_guard lock(mutex_);
    if (GetState() != State::ONLINE) {
        return std::make_error_code(std::errc::not_connected);
    }
    if (hello_pending_) {
        return std::make_error_code(std::errc::operation_in_progress);
    }
    hello_pending_ = true;
    hello_posted_  = true;
    loop_.Wake();
    return {};
}

/**
 * @brief Start, dispatch and deterministically release all worker-owned state.
 */
void Engine::Run() {
    loop_.Guard([this] {
        if (!IsStopping()) {
            Open();
        } else {
            loop_.Halt();
        }
    });
    const auto error = loop_.Run([this] { Execute(); });
    {
        const std::lock_guard lock(mutex_);
        Transition(State::STOPPING);
    }
    if (error) {
        Notify({.kind_ = Event::Kind::FAILURE, .error_ = error, .local_port_ = listen_port_});
    }
    loop_.Cancel(retry_timer_);
    loop_.Cancel(shutdown_timer_);
    while (!peers_.empty()) {
        Drop(peers_.begin()->first, error);
    }
    for (const auto& [request, state] : resolving_) {
        uv_cancel(reinterpret_cast<uv_req_t*>(request));
    }
    if (transport_) {
        transport_->Stop();
    }
    loop_.Drain();
    if (active_push_) {
        active_push_->result_.error_ = std::make_error_code(std::errc::operation_canceled);
        Complete(*active_push_);
        active_push_.reset();
    }
    // Producers can no longer publish, so this queue is now exclusively worker-owned.
    while (!pushes_.empty()) {
        auto request = std::move(pushes_.front());
        pushes_.pop_front();
        request.result_.error_ = std::make_error_code(std::errc::operation_canceled);
        Complete(request);
    }
    Transition(State::STOPPED);
    Notify(
        {.kind_       = Event::Kind::STOPPED,
         .error_      = error ? error : terminal_error_,
         .local_port_ = listen_port_});
}

/**
 * @brief Attach the selected transport and publish the bound listener or start dialing.
 */
void Engine::Open() {
    const auto protocol = server_ ? server_options_.transport_ : client_.transport_;
    const auto capacity = server_ ? server_options_.max_connections_
                                  : std::max<std::size_t>(1, client_.candidates_.size());
    const auto queue    = server_ ? server_options_.max_peer_queue_bytes_ : 32 * 1024;
    const auto pending  = server_ ? server_options_.max_transport_queue_bytes_ : capacity * queue;
    transport_          = protocol == TransportProtocol::TCP
                              ? MakeTcp(loop_, *this, capacity, queue, pending)
                              : MakeKcp(loop_, *this, capacity, queue, pending);
    if (!server_) {
        Dial();
        return;
    }
    if (server_options_.reserve_connections_ > 0) {
        peers_.reserve(server_options_.reserve_connections_);
        sessions_.reserve(server_options_.reserve_connections_);
        transport_->Reserve(server_options_.reserve_connections_);
    }
    sockaddr_storage address{};
    const auto&      endpoint = server_options_.endpoint_;
    int              status   = UV_EINVAL;
    if (ParseAddress(
            endpoint.host_.c_str(), static_cast<std::uint16_t>(endpoint.port_ + shard_), address)) {
        status = transport_->Listen(reinterpret_cast<const sockaddr*>(&address), listen_port_);
    }
    if (status != 0) {
        terminal_error_ = UvError(status);
        Notify({.kind_ = Event::Kind::FAILURE, .error_ = terminal_error_});
        loop_.Halt();
    } else if (Transition(State::LISTENING)) {
        Notify({.kind_ = Event::Kind::LISTENING, .local_port_ = listen_port_});
    }
}

/**
 * @brief Run a bounded set of commands, yielding to deadlines and native I/O.
 */
void Engine::Execute() {
    if (IsStopping()) {
        ShutdownTurn();
        return;
    }
    if (!server_) {
        bool send = false;
        {
            const std::lock_guard lock(mutex_);
            send = std::exchange(hello_posted_, false);
        }
        if (send) {
            const auto found = peers_.find(selected_);
            if (found != peers_.end() && found->second.phase_ == PeerState::Phase::ONLINE) {
                auto& peer = found->second;
                if (const auto error = Probe(peer)) {
                    if (error == std::errc::no_buffer_space ||
                        error == std::errc::not_enough_memory) {
                        FinishHello(peer, error);
                    } else {
                        Drop(peer.id_, error);
                        AdvanceClient();
                    }
                } else {
                    peer.dial_->hello_timer_ = loop_.After(
                        static_cast<std::uint64_t>(client_.hello_timeout_.count()),
                        [this, id = peer.id_] {
                            auto& live               = peers_.at(id);
                            live.dial_->hello_timer_ = Loop::no_timer_;
                            FinishHello(live, std::make_error_code(std::errc::timed_out));
                        });
                }
            }
        }
        return;
    }
    for (std::size_t count = 0; count < 64 && !IsStopping(); ++count) {
        if (!active_push_) {
            const std::lock_guard lock(mutex_);
            if (pushes_.empty()) {
                return;
            }
            active_push_.emplace(std::move(pushes_.front()));
            pushes_.pop_front();
            if (active_push_->session_.empty()) {
                active_push_->cursor_           = first_online_;
                active_push_->cutoff_           = epoch_;
                active_push_->result_.targeted_ = OnlineCount();
            }
        }
        if (!ProcessPush()) {
            break;
        }
        Complete(*active_push_);
        active_push_.reset();
    }
    loop_.Wake();
}

/**
 * @brief Stop accepting and allow submitted transport bytes to drain within a fixed deadline.
 */
void Engine::ShutdownTurn() {
    if (!transport_) {
        loop_.Halt();
        return;
    }
    if (shutdown_deadline_ == 0) {
        transport_->StopAccepting();
        loop_.Cancel(retry_timer_);
        {
            const std::lock_guard lock(mutex_);
            shutdown_deadline_ = stop_deadline_;
        }
        if (loop_.Now() >= shutdown_deadline_ || (peers_.empty() && transport_->Empty())) {
            loop_.Halt();
            return;
        }
        shutdown_timer_ = loop_.At(shutdown_deadline_, [this] {
            shutdown_timer_ = Loop::no_timer_;
            loop_.Halt();
        });
    }
    if (loop_.Now() >= shutdown_deadline_) {
        loop_.Halt();
        return;
    }
    const auto close = peers_.empty() ? Frame{} : Encode(Command::CLOSE, {});
    for (std::size_t count = 0; count < 256 && !peers_.empty() && loop_.Now() < shutdown_deadline_;
         ++count) {
        auto& peer = peers_.begin()->second;
        // A client interrupted before authentication must never send CLOSE as its first frame.
        const bool established = peer.phase_ != PeerState::Phase::DIALING &&
                                 (server_ || peer.phase_ != PeerState::Phase::AUTH);
        const bool flush = established && !Send(peer.id_, close);
        Drop(peer.id_, {}, flush);
    }
    if (loop_.Now() >= shutdown_deadline_ || (peers_.empty() && transport_->Empty())) {
        loop_.Halt();
    } else if (!peers_.empty()) {
        loop_.Wake();
    }
}

/**
 * @brief Recheck shutdown when the last pending native stream retires.
 */
void Engine::TransportDrained() noexcept {
    if (shutdown_timer_ != Loop::no_timer_) {
        loop_.Wake();
    }
}

/**
 * @brief Advance the current unicast or a bounded broadcast segment.
 * @return True when done.
 */
bool Engine::ProcessPush() {
    auto&      request  = *active_push_;
    const auto transmit = [&](PeerState& peer) {
        const auto error = Send(peer.id_, request.frame_, false);
        if (!error) {
            ++request.result_.queued_;
        } else {
            if (!request.result_.error_) {
                request.result_.error_ = error;
            }
            if (error != std::errc::no_buffer_space && error != std::errc::not_enough_memory) {
                Drop(peer.id_, error);
            }
        }
    };
    if (!request.session_.empty()) {
        const auto found = sessions_.find(request.session_);
        if (found == sessions_.end()) {
            request.result_.error_ = std::make_error_code(std::errc::not_connected);
        } else {
            request.result_.targeted_ = 1;
            transmit(*found->second);
        }
        return true;
    }
    std::size_t budget = 256;
    while (request.cursor_ && request.cursor_->online_epoch_ <= request.cutoff_ && budget > 0) {
        auto* peer      = request.cursor_;
        request.cursor_ = peer->next_online_;
        transmit(*peer);
        --budget;
    }
    if (request.cursor_ && request.cursor_->online_epoch_ <= request.cutoff_) {
        return false;
    }
    if (!request.result_.error_ && request.result_.queued_ != request.result_.targeted_) {
        request.result_.error_ = std::make_error_code(std::errc::not_connected);
    }
    return true;
}

/**
 * @brief Publish push status outside the producer lock.
 * @param request Completed request.
 */
void Engine::Complete(PushRequest& request) noexcept {
    {
        const std::lock_guard lock(mutex_);
        --pending_pushes_;
        pending_bytes_ -= request.charge_;
    }
    if (request.completion_ && notify_.load(std::memory_order_relaxed)) {
        try {
            request.completion_(request.result_);
        } catch (...) {
            // A user callback cannot interrupt other completion delivery.
        }
    }
}

/**
 * @brief Deliver one event while isolating user callback failures.
 * @param event Borrowed event.
 */
void Engine::Notify(const Event& event) const noexcept {
    if (events_ && notify_.load(std::memory_order_relaxed)) {
        try {
            auto published   = event;
            published.shard_ = shard_;
            events_(published);
        } catch (...) {
            // The I/O loop stays available to other connections.
        }
    }
}

/**
 * @brief Build a connection event.
 * @param kind Discriminator.
 * @param peer Connection.
 * @param error Optional failure.
 * @return Borrowed event.
 */
Event Engine::MakeEvent(Event::Kind kind, const PeerState& peer, std::error_code error)
    const noexcept {
    return {
        .kind_          = kind,
        .connection_id_ = peer.id_,
        .session_id_ =
            server_ ? std::string_view(peer.session_) : std::string_view(client_.session_id_),
        .error_      = error,
        .local_port_ = peer.local_port_,
        .peer_port_  = peer.peer_port_,
        .retry_      = peer.dial_ ? peer.dial_->retry_ : 0,
        .peer_host_  = server_ ? std::string_view{} : Target(peer.dial_->endpoint_).host_,
        .candidate_  = peer.candidate_};
}

/**
 * @brief Allocate a connection identity.
 * @return Never-reused generation within this engine.
 */
std::uint64_t Engine::NextId() noexcept {
    return ++last_id_;
}

/**
 * @brief Submit a frame.
 * @param id Peer.
 * @param frame Wire data.
 * @param control Whether this is internal protocol traffic.
 * @return Submission status.
 */
std::error_code Engine::Send(std::uint64_t id, const Frame& frame, bool control) {
    return UvError(transport_->Send(id, frame, control));
}

/**
 * @brief Transition to authentication.
 * @param id Generation.
 * @param localPort Local port.
 * @param peerPort Remote port.
 */
void Engine::Connected(std::uint64_t id, std::uint16_t localPort, std::uint16_t peerPort) {
    if (IsStopping()) {
        transport_->Close(id);
        return;
    }
    if (server_ && !peers_.try_emplace(id).second) {
        transport_->Close(id);
        return;
    }
    const auto found = peers_.find(id);
    if (found == peers_.end()) {
        transport_->Close(id);
        return;
    }
    if (!server_ && loop_.DeadlineReached(found->second.timer_)) {
        return;
    }
    auto& peer       = found->second;
    peer.id_         = id;
    peer.local_port_ = localPort;
    peer.peer_port_  = peerPort;
    peer.phase_      = PeerState::Phase::AUTH;
    if (!server_ && !peer.candidate_ && !Transition(State::AUTHENTICATING)) {
        return;
    }
    Timeout(
        peer,
        server_ ? server_options_.auth_timeout_ : client_.auth_timeout_,
        MakeError(Error::AUTH_TIMEOUT));
    Notify(MakeEvent(Event::Kind::CONNECTED, peer));
    if (!server_ && !IsStopping() && !loop_.DeadlineReached(peer.timer_)) {
        if (const auto error =
                Send(id, EncodeAuth(client_.session_id_, client_.verification_, peer.candidate_))) {
            Drop(id, error);
            AdvanceClient();
        }
    }
}

/**
 * @brief Consume stream frames.
 * @param id Peer generation.
 * @param bytes Transport input.
 */
void Engine::Receive(std::uint64_t id, std::string_view bytes) {
    const auto found = peers_.find(id);
    if (found == peers_.end() || IsStopping() ||
        found->second.phase_ == PeerState::Phase::DIALING) {
        return;
    }
    auto&           peer = found->second;
    std::error_code failure;
    const auto      limit = server_ ? std::min(kMaxAuthBytes, server_options_.max_packet_bytes_)
                                    : client_.max_packet_bytes_;
    const auto      parseError =
        peer.parser_.Feed(bytes, limit, [&](Command command, std::string_view body) {
            // Libuv can deliver an I/O callback before the wheel dispatches a due timeout.
            if ((!server_ || peer.phase_ != PeerState::Phase::ONLINE || peer.ping_ != 0) &&
                loop_.DeadlineReached(peer.timer_)) {
                return false;
            }
            failure = server_ ? ServerFrame(peer, command, body) : ClientFrame(peer, command, body);
            return !failure && !IsStopping();
        });
    if (parseError || failure) {
        const bool reject =
            failure == MakeError(Error::AUTH_REJECTED) || failure == MakeError(Error::WRONG_SHARD);
        if (reject) {
            Notify(MakeEvent(Event::Kind::AUTH_FAILED, peer, failure));
        }
        const bool flush =
            failure == MakeError(Error::PEER_CLOSED) ||
            (!server_ && failure == MakeError(Error::SESSION_REPLACED)) ||
            (reject && (server_ ? !Send(id, Encode(Command::AUTH_FAILED, {})) : true));
        Drop(id, parseError ? parseError : failure, flush);
    }
    if (!server_) {
        AdvanceClient();
    }
}

/**
 * @brief Handle a native error.
 * @param id Peer or zero for listener.
 * @param status Libuv status.
 */
void Engine::Failed(std::uint64_t id, int status) {
    if (IsStopping()) {
        return;
    }
    if (id == 0) {
        Notify(
            {.kind_ = Event::Kind::FAILURE, .error_ = UvError(status), .local_port_ = listen_port_});
        return;
    }
    const auto found = peers_.find(id);
    if (found == peers_.end()) {
        return;
    }
    auto failure = UvError(status);
    if (!server_) {
        if (loop_.DeadlineReached(found->second.timer_)) {
            return;
        }
        failure = FallbackAddress(found->second, failure);
        if (!failure) {
            return;
        }
    }
    Drop(id, failure);
    if (!server_) {
        AdvanceClient();
    }
}

/**
 * @brief Remove a peer before exposing disconnection.
 * @param id Peer.
 * @param error Close reason.
 * @param flush Allow native transport to flush an authentication rejection.
 */
void Engine::Drop(std::uint64_t id, std::error_code error, bool flush) {
    const auto found = peers_.find(id);
    transport_->Close(id, flush);
    if (found == peers_.end()) {
        return;
    }
    auto& peer = found->second;
    if (peer.dial_) {
        if (peer.dial_->resolve_) {
            uv_cancel(reinterpret_cast<uv_req_t*>(peer.dial_->resolve_));
        }
        loop_.Cancel(peer.dial_->hello_timer_);
    }
    loop_.Cancel(peer.timer_);
    if (server_ && peer.online_epoch_ != 0) {
        Unlink(peer);
    }
    if (!server_) {
        if (selected_ == id) {
            const bool hasBackup = peer.phase_ == PeerState::Phase::ACTIVATING && peers_.size() > 1;
            Transition(hasBackup ? State::SELECTING : State::DISCONNECTED);
            FinishHello(peer, error ? error : std::make_error_code(std::errc::operation_canceled));
            selected_ = 0;
        }
        if (error) {
            last_failure_ = error;
        }
    }
    // Extract keeps callback views valid after the generation leaves the active index.
    auto removed = peers_.extract(found);
    Notify(MakeEvent(Event::Kind::DISCONNECTED, removed.mapped(), error));
}

/**
 * @brief Replace a phase deadline.
 * @param peer Connection.
 * @param delay Relative duration.
 * @param error Reason if the deadline elapses.
 */
void Engine::Timeout(PeerState& peer, std::chrono::milliseconds delay, std::error_code error) {
    TimeoutAt(peer, loop_.Now() + static_cast<std::uint64_t>(delay.count()), error);
}

void Engine::TimeoutAt(PeerState& peer, std::uint64_t deadline, std::error_code error) {
    loop_.Cancel(peer.timer_);
    peer.timer_ =
        loop_.At(deadline, [this, id = peer.id_, error] {
            auto& live  = peers_.at(id);
            live.timer_ = Loop::no_timer_;
            if (IsStopping()) {
                return;
            }
            const auto failure = server_ ? error : FallbackAddress(live, error);
            if (!failure) {
                return;
            }
            // An expired candidate can still be waiting on another node's measurements.
            const bool flush = server_ && live.phase_ == PeerState::Phase::PROBE &&
                               !Send(id, Encode(Command::CLOSE, {}));
            Drop(id, failure, flush);
            if (!server_) {
                AdvanceClient();
            }
        });
}

}  // namespace XOS::Comet::Detail
