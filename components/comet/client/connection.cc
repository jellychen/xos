/**
 * @file connection.cc
 * @brief Dials fresh client connections, authenticates and selects the fastest verified server.
 */

#include "../engine.h"
#include "../backend/uv/uv-error.h"
#include "../error.h"
#include "../shard.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace XOS::Comet::Detail {

/**
 * @brief Borrow one user-configured target.
 * @param index Candidate index.
 * @return Endpoint.
 */
const Endpoint& Engine::Target(std::size_t index) const noexcept {
    return client_.candidates_.empty() ? client_.endpoint_ : client_.candidates_[index];
}

/**
 * @brief Create one generation per candidate and begin a new connection round.
 */
void Engine::Dial() {
    if (IsStopping()) {
        return;
    }
    const auto count = std::max<std::size_t>(1, client_.candidates_.size());
    if (!Transition(count > 1 ? State::SELECTING : State::CONNECTING)) {
        return;
    }
    if (!transport_->Empty()) {
        // The previous logical round is over. Retiring writes cannot hold its connection slots.
        transport_->Stop();
    }
    starting_ = true;
    last_failure_.clear();
    for (std::size_t index = 0; index < count && !IsStopping(); ++index) {
        auto       dial       = std::make_unique<DialState>();
        const auto id         = NextId();
        auto&      peer       = peers_.try_emplace(id).first->second;
        peer.id_              = id;
        peer.dial_            = std::move(dial);
        peer.dial_->endpoint_ = index;
        peer.dial_->retry_    = retry_;
        const auto& target    = Target(index);
        peer.peer_port_       = static_cast<std::uint16_t>(
            target.port_ + GetSessionShard(client_.session_id_, target.shards_));
        peer.candidate_ = count > 1;
        if (!peer.candidate_) {
            selected_ = id;
        }
        peer.dial_->connect_deadline_ =
            loop_.Now() + static_cast<std::uint64_t>(client_.connect_timeout_.count());
        TimeoutAt(peer, peer.dial_->connect_deadline_, MakeError(Error::CONNECT_TIMEOUT));
        Notify(MakeEvent(Event::Kind::CONNECTING, peer));
        if (!IsStopping() && !loop_.DeadlineReached(peer.timer_)) {
            Resolve(peer);
        }
    }
    starting_ = false;
    AdvanceClient();
}

/**
 * @brief Resolve a hostname asynchronously, or connect a literal.
 * @param peer New generation.
 */
void Engine::Resolve(PeerState& peer) {
    const auto       id       = peer.id_;
    const auto&      endpoint = Target(peer.dial_->endpoint_);
    sockaddr_storage numeric{};
    if (ParseAddress(endpoint.host_.c_str(), peer.peer_port_, numeric)) {
        const int status = transport_->Connect(id, reinterpret_cast<const sockaddr*>(&numeric));
        if (status != 0) {
            Drop(id, UvError(status));
        }
        return;
    }
    // A canceled DNS request may already be executing in the resolver pool.
    if (resolving_.size() >= 64) {
        Drop(id, std::make_error_code(std::errc::resource_unavailable_try_again));
        return;
    }
    auto resolution           = std::make_unique<Resolution>();
    resolution->id_           = id;
    resolution->service_      = std::to_string(peer.peer_port_);
    resolution->request_.data = this;
    auto*       request       = &resolution->request_;
    const auto* service       = resolution->service_.c_str();
    resolving_.emplace(request, std::move(resolution));
    peer.dial_->resolve_ = request;
    addrinfo hints{};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = client_.transport_ == TransportProtocol::TCP ? SOCK_STREAM : SOCK_DGRAM;
    hints.ai_flags    = AI_NUMERICSERV;
    const int status  = uv_getaddrinfo(
        loop_.Native(),
        request,
        [](uv_getaddrinfo_t* lookup, int result, addrinfo* addresses) {
            std::unique_ptr<addrinfo, decltype(&uv_freeaddrinfo)> owned(addresses, uv_freeaddrinfo);
            auto& engine = *static_cast<Engine*>(lookup->data);
            engine.loop_.Guard([&] { engine.Resolved(lookup, result, addresses); });
        },
        endpoint.host_.c_str(),
        service,
        &hints);
    if (status != 0) {
        peer.dial_->resolve_ = nullptr;
        resolving_.erase(request);
        Drop(id, UvError(status));
    }
}

/**
 * @brief Consume an address list and start the first usable native connection.
 * @param request Completed native lookup.
 * @param status Native lookup result.
 * @param addresses Borrowed IP address list.
 */
void Engine::Resolved(uv_getaddrinfo_t* request, int status, const addrinfo* addresses) {
    auto resolved = resolving_.extract(request);
    if (resolved.empty()) {
        return;
    }
    const auto id    = resolved.mapped()->id_;
    const auto found = peers_.find(id);
    if (found == peers_.end()) {
        return;
    }
    found->second.dial_->resolve_ = nullptr;
    if (IsStopping() || loop_.DeadlineReached(found->second.timer_)) {
        return;
    }
    auto failure = UvError(status);
    if (!failure) {
        auto alternatives = std::make_unique<std::vector<sockaddr_storage>>();
        for (auto* entry = addresses; entry && alternatives->size() < 16; entry = entry->ai_next) {
            if (entry->ai_addr && (entry->ai_family == AF_INET || entry->ai_family == AF_INET6) &&
                static_cast<std::size_t>(entry->ai_addrlen) <= sizeof(sockaddr_storage)) {
                auto& address = alternatives->emplace_back();
                std::memcpy(&address, entry->ai_addr, static_cast<std::size_t>(entry->ai_addrlen));
            }
        }
        std::reverse(alternatives->begin(), alternatives->end());
        found->second.dial_->alternatives_ = std::move(alternatives);
        failure = TryAddress(found->second);
        if (!failure) {
            return;
        }
    }
    Drop(id, failure);
    AdvanceClient();
}

/**
 * @brief Try alternate addresses within the current application attempt.
 * @param peer Current attempt and remaining address list.
 * @return Submission status. Preserve unsupported transports across DNS resolution.
 */
std::error_code Engine::TryAddress(PeerState& peer) {
    const auto id        = peer.id_;
    auto&      dial      = *peer.dial_;
    auto&      addresses = *dial.alternatives_;
    int        status    = UV_EHOSTUNREACH;
    while (!addresses.empty() && !IsStopping()) {
        const auto now = loop_.Now();
        if (now >= dial.connect_deadline_) {
            return MakeError(Error::CONNECT_TIMEOUT);
        }
        // Reserve time for later addresses when an earlier TCP connect stalls.
        const auto remaining = dial.connect_deadline_ - now;
        const auto slice     = (remaining + addresses.size() - 1) / addresses.size();
        const auto address   = addresses.back();
        addresses.pop_back();
        TimeoutAt(peer, now + slice, MakeError(Error::CONNECT_TIMEOUT));
        status = transport_->Connect(id, reinterpret_cast<const sockaddr*>(&address));
        if (status == 0) {
            return {};
        }
        transport_->Close(id);
    }
    return UvError(status);
}

/**
 * @brief Close the failed native address and try a different one in the same DNS result.
 * @param peer Outgoing attempt.
 * @param failure Previous address failure.
 * @return Success if another connection started, or the final failure.
 */
std::error_code Engine::FallbackAddress(PeerState& peer, std::error_code failure) {
    if ((peer.phase_ != PeerState::Phase::AUTH && peer.phase_ != PeerState::Phase::DIALING) ||
        !peer.dial_->alternatives_ || peer.dial_->alternatives_->empty()) {
        return failure;
    }
    if (peer.phase_ == PeerState::Phase::AUTH) {
        peer.dial_->connect_deadline_ =
            loop_.Now() + static_cast<std::uint64_t>(client_.connect_timeout_.count());
    }
    transport_->Close(peer.id_);
    peer.phase_  = PeerState::Phase::DIALING;
    peer.parser_ = {};
    if (!peer.candidate_) {
        Transition(State::CONNECTING);
    }
    return TryAddress(peer);
}

/**
 * @brief Choose a verified candidate or schedule a fresh configured retry.
 */
void Engine::AdvanceClient() {
    if (starting_ || IsStopping() || selected_ != 0 || retry_timer_ != Loop::no_timer_) {
        return;
    }
    if (peers_.empty()) {
        Transition(State::DISCONNECTED);
        // A replacement is intentional and a missing transport cannot recover on a timer.
        if (last_failure_ == MakeError(Error::SESSION_REPLACED) ||
            last_failure_ == std::errc::operation_not_supported) {
            terminal_error_ = last_failure_;
            Transition(State::STOPPING);
            loop_.Halt();
            return;
        }
        if (retry_ >= client_.reconnect_attempts_) {
            terminal_error_ = last_failure_;
            Transition(State::STOPPING);
            Notify(
                {.kind_       = Event::Kind::RETRIES_EXHAUSTED,
                 .session_id_ = client_.session_id_,
                 .error_      = last_failure_,
                 .retry_      = retry_});
            loop_.Halt();
            return;
        }
        if (!Transition(State::RETRY_WAIT)) {
            return;
        }
        ++retry_;
        retry_timer_ =
            loop_.After(static_cast<std::uint64_t>(client_.reconnect_delay_.count()), [this] {
                retry_timer_ = Loop::no_timer_;
                Dial();
            });
        Notify(
            {.kind_       = Event::Kind::RETRY_SCHEDULED,
             .session_id_ = client_.session_id_,
             .error_      = last_failure_,
             .retry_      = retry_});
        return;
    }

    PeerState* best = nullptr;
    for (auto& [id, peer] : peers_) {
        if (peer.phase_ != PeerState::Phase::STANDBY) {
            return;
        }
        if (!best || peer.dial_->sample_ < best->dial_->sample_ ||
            (peer.dial_->sample_ == best->dial_->sample_ &&
             peer.dial_->endpoint_ < best->dial_->endpoint_)) {
            best = &peer;
        }
    }
    if (!Transition(State::AUTHENTICATING)) {
        return;
    }
    selected_        = best->id_;
    best->candidate_ = false;
    best->phase_     = PeerState::Phase::ACTIVATING;
    Timeout(*best, client_.auth_timeout_, MakeError(Error::AUTH_TIMEOUT));
    if (const auto error = Send(selected_, Encode(Command::ACTIVATE, {}))) {
        Drop(selected_, error);
        AdvanceClient();
    }
}

/**
 * @brief Process a server frame according to the current client phase.
 * @param peer Sending peer.
 * @param command Protocol command.
 * @param body Borrowed application or control bytes.
 * @return Error when this connection should be removed.
 */
std::error_code Engine::ClientFrame(PeerState& peer, Command command, std::string_view body) {
    using Phase        = PeerState::Phase;
    const auto invalid = MakeError(Error::PROTOCOL);
    if (command == Command::AUTH_FAILED && body.empty() &&
        (peer.phase_ == Phase::AUTH || peer.phase_ == Phase::ACTIVATING)) {
        return MakeError(Error::AUTH_REJECTED);
    }
    if (command == Command::CLOSE) {
        if (body.empty()) {
            return MakeError(Error::PEER_CLOSED);
        }
        return peer.phase_ == Phase::ONLINE && body.size() == 1 && body.front() == kCloseReplaced
                   ? MakeError(Error::SESSION_REPLACED)
                   : invalid;
    }
    if (peer.phase_ == Phase::AUTH && peer.candidate_) {
        if (command != Command::PROBE_OK || !body.empty()) {
            return invalid;
        }
        peer.phase_ = Phase::PROBE;
        Timeout(peer, client_.hello_timeout_, std::make_error_code(std::errc::timed_out));
        return Probe(peer);
    }
    if (peer.phase_ == Phase::PROBE) {
        if (command != Command::HELLO || body.size() != kNumberSize ||
            GetNumber(body.data()) != peer.dial_->hello_token_) {
            return invalid;
        }
        peer.phase_ = Phase::STANDBY;
        peer.dial_->sample_ =
            std::chrono::microseconds((uv_hrtime() - peer.dial_->hello_sent_) / 1000);
        loop_.Cancel(peer.timer_);
        auto event        = MakeEvent(Event::Kind::HELLO, peer);
        event.round_trip_ = peer.dial_->sample_;
        Notify(event);
        return {};
    }
    if (peer.phase_ == Phase::AUTH || peer.phase_ == Phase::ACTIVATING) {
        if (command != Command::AUTH_OK || !body.empty()) {
            return invalid;
        }
        peer.phase_ = Phase::ONLINE;
        peer.dial_->alternatives_.reset();
        retry_ = 0;
        if (!Transition(State::ONLINE)) {
            return std::make_error_code(std::errc::operation_canceled);
        }
        Timeout(peer, client_.heartbeat_timeout_, MakeError(Error::HEARTBEAT_TIMEOUT));
        if (peers_.size() > 1) {
            const auto close = Encode(Command::CLOSE, {});
            for (auto cursor = peers_.begin(); cursor != peers_.end();) {
                const auto id = (cursor++)->first;
                if (id != peer.id_) {
                    const bool flush = !Send(id, close);
                    Drop(id, {}, flush);
                }
            }
        }
        Notify(MakeEvent(Event::Kind::AUTHENTICATED, peer));
        return {};
    }
    if (peer.phase_ != Phase::ONLINE) {
        return invalid;
    }
    if (command == Command::PING && body.size() == kNumberSize && GetNumber(body.data()) != 0) {
        if (const auto error = Send(peer.id_, Encode(Command::PONG, body))) {
            return error;
        }
        Timeout(peer, client_.heartbeat_timeout_, MakeError(Error::HEARTBEAT_TIMEOUT));
        Notify(MakeEvent(Event::Kind::PING, peer));
        return {};
    }
    if (command == Command::HELLO && body.size() == kNumberSize) {
        // A valid but late echo must not close an otherwise healthy session.
        const auto timer = peer.dial_->hello_timer_;
        if (timer != Loop::no_timer_ && GetNumber(body.data()) == peer.dial_->hello_token_ &&
            !loop_.DeadlineReached(timer)) {
            FinishHello(peer);
        }
        return {};
    }

    const bool text   = command == Command::TEXT || command == Command::TEXT_LZ4;
    const bool binary = command == Command::BINARY || command == Command::BINARY_LZ4;
    if (!text && !binary) {
        return invalid;
    }
    if (command == Command::TEXT_LZ4 || command == Command::BINARY_LZ4) {
        if (const auto error = DecodeLz4(body, client_.max_packet_bytes_, decoded_)) {
            return error;
        }
        body = decoded_;
    }
    auto event  = MakeEvent(text ? Event::Kind::TEXT : Event::Kind::BINARY, peer);
    event.data_ = body;
    Notify(event);
    return {};
}

/**
 * @brief Send a diagnostic token.
 * @param peer Target.
 * @return Transport submission result.
 */
std::error_code Engine::Probe(PeerState& peer) {
    if (++sequence_ == 0) {
        ++sequence_;
    }
    peer.dial_->hello_token_ = sequence_;
    peer.dial_->hello_sent_  = uv_hrtime();
    char token[kNumberSize]{};
    PutNumber(token, sequence_);
    return Send(peer.id_, Encode(Command::HELLO, {token, sizeof(token)}));
}

/**
 * @brief Resolve one user HELLO request.
 * @param peer Probed connection.
 * @param error Result.
 */
void Engine::FinishHello(PeerState& peer, std::error_code error) {
    {
        const std::lock_guard lock(mutex_);
        if (!hello_pending_) {
            return;
        }
        hello_pending_ = false;
        hello_posted_  = false;
    }
    loop_.Cancel(peer.dial_->hello_timer_);
    auto event = MakeEvent(Event::Kind::HELLO, peer, error);
    if (!error) {
        event.round_trip_ =
            std::chrono::microseconds((uv_hrtime() - peer.dial_->hello_sent_) / 1000);
    }
    Notify(event);
}

}  // namespace XOS::Comet::Detail
