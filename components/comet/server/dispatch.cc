/**
 * @file dispatch.cc
 * @brief Handles authentication, online registration, heartbeat and diagnostics on the server.
 */

#include "../engine.h"
#include "../error.h"
#include "../shard.h"

namespace XOS::Comet::Detail {

/**
 * @brief Dispatch one client command.
 * @param peer Sending connection.
 * @param command Wire command.
 * @param body Borrowed frame body.
 * @return Error for a malformed, rejected or failed operation.
 */
std::error_code Engine::ServerFrame(PeerState& peer, Command command, std::string_view body) {
    using Phase = PeerState::Phase;
    if (peer.phase_ == Phase::AUTH) {
        return command == Command::AUTH ? Authenticate(peer, body) : MakeError(Error::PROTOCOL);
    }
    if (command == Command::CLOSE && body.empty()) {
        return MakeError(Error::PEER_CLOSED);
    }
    if ((peer.phase_ == Phase::ONLINE || peer.phase_ == Phase::PROBE) &&
        command == Command::HELLO && body.size() == kNumberSize) {
        if (const auto error = Send(peer.id_, Encode(Command::HELLO, body))) {
            return error;
        }
        Notify(MakeEvent(Event::Kind::HELLO, peer));
        return {};
    }
    if (peer.phase_ == Phase::PROBE && command == Command::ACTIVATE && body.empty()) {
        return Activate(peer);
    }
    if (peer.phase_ == Phase::ONLINE && command == Command::PONG && body.size() == kNumberSize &&
        peer.ping_ != 0 && peer.ping_ == GetNumber(body.data())) {
        peer.ping_          = 0;
        peer.received_pong_ = true;
        PingLater(peer);
        Notify(MakeEvent(Event::Kind::PONG, peer));
        return {};
    }
    return MakeError(Error::PROTOCOL);
}

/**
 * @brief Validate session syntax, a currently valid passphrase and the optional session validator.
 * @param peer Incoming connection.
 * @param body Session-length field, session bytes and verification bytes.
 * @return Validation or control-send result.
 */
std::error_code Engine::Authenticate(PeerState& peer, std::string_view body) {
    if (body.size() <= kNumberSize) {
        return MakeError(Error::AUTH_REJECTED);
    }
    const auto sizeAndFlags = GetNumber(body.data());
    const auto sessionSize  = sizeAndFlags & ~kProbeFlag;
    if (sessionSize == 0 || sessionSize >= body.size() - kNumberSize) {
        return MakeError(Error::AUTH_REJECTED);
    }
    const auto session      = body.substr(kNumberSize, sessionSize);
    const auto verification = body.substr(kNumberSize + sessionSize);
    if (!credentials_->Contains(verification)) {
        return MakeError(Error::AUTH_REJECTED);
    }
    if (GetSessionShard(session, server_options_.endpoint_.shards_) != shard_) {
        return MakeError(Error::WRONG_SHARD);
    }
    if (authenticate_) {
        try {
            if (!authenticate_(session, verification)) {
                return MakeError(Error::AUTH_REJECTED);
            }
        } catch (...) {
            return MakeError(Error::AUTH_REJECTED);
        }
    }
    if (!notify_.load(std::memory_order_relaxed) || IsStopping()) {
        return std::make_error_code(std::errc::operation_canceled);
    }
    peer.session_ = session;
    if ((sizeAndFlags & kProbeFlag) != 0) {
        peer.candidate_ = true;
        peer.phase_     = PeerState::Phase::PROBE;
        Timeout(peer, server_options_.candidate_timeout_, MakeError(Error::AUTH_TIMEOUT));
        return Send(peer.id_, Encode(Command::PROBE_OK, {}));
    }
    return Activate(peer);
}

/**
 * @brief Publish an authenticated online connection.
 * @param peer Verified peer.
 * @return Control send status.
 */
std::error_code Engine::Activate(PeerState& peer) {
    const auto accepted = Encode(Command::AUTH_OK, {});
    PingLater(peer);
    auto [position, inserted] = sessions_.try_emplace(peer.session_, &peer);
    Frame           replacement;
    std::error_code error;
    try {
        if (!inserted) {
            replacement = Encode(Command::CLOSE, {&kCloseReplaced, 1});
        }
        error = Send(peer.id_, accepted);
    } catch (...) {
        if (inserted) {
            sessions_.erase(position);
        }
        throw;
    }
    if (error) {
        if (inserted) {
            sessions_.erase(position);
        }
        return error;
    }

    std::uint64_t displaced = 0;
    if (!inserted) {
        auto& old = *position->second;
        displaced = old.id_;
        // Move the existing node so the key borrows the new owner's session bytes.
        auto entry = sessions_.extract(position);
        Unlink(old, false);
        entry.key()    = peer.session_;
        entry.mapped() = &peer;
        sessions_.insert(std::move(entry));
    }
    peer.phase_           = PeerState::Phase::ONLINE;
    peer.candidate_       = false;
    peer.online_epoch_    = ++epoch_;
    peer.previous_online_ = last_online_;
    if (last_online_) {
        last_online_->next_online_ = &peer;
    } else {
        first_online_ = &peer;
    }
    last_online_ = &peer;
    if (inserted) {
        online_.fetch_add(1, std::memory_order_relaxed);
        total_online_->fetch_add(1, std::memory_order_relaxed);
    } else {
        // The replacement already owns the session when the retired peer's callback runs.
        Drop(displaced, MakeError(Error::SESSION_REPLACED), !Send(displaced, replacement));
    }
    Notify(MakeEvent(Event::Kind::AUTHENTICATED, peer));
    return {};
}

/**
 * @brief Erase session indexes and advance a live broadcast cursor.
 * @param peer Removed peer.
 * @param decrement Whether the logical session went offline.
 */
void Engine::Unlink(PeerState& peer, bool decrement) noexcept {
    sessions_.erase(peer.session_);
    if (active_push_ && active_push_->cursor_ == &peer) {
        active_push_->cursor_ = peer.next_online_;
    }
    if (peer.previous_online_) {
        peer.previous_online_->next_online_ = peer.next_online_;
    } else {
        first_online_ = peer.next_online_;
    }
    if (peer.next_online_) {
        peer.next_online_->previous_online_ = peer.previous_online_;
    } else {
        last_online_ = peer.previous_online_;
    }
    peer.online_epoch_ = 0;
    if (decrement) {
        online_.fetch_sub(1, std::memory_order_relaxed);
        total_online_->fetch_sub(1, std::memory_order_relaxed);
    }
}

/**
 * @brief Schedule the next heartbeat and expect an exact reply.
 * @param peer Online peer.
 */
void Engine::PingLater(PeerState& peer) {
    loop_.Cancel(peer.timer_);
    const auto interval = static_cast<std::uint64_t>(server_options_.ping_interval_.count());
    const auto delay =
        peer.received_pong_ ? interval : 1 + (peer.id_ * 11400714819323198485ull) % interval;
    peer.timer_ = loop_.After(delay, [this, id = peer.id_] {
        auto& live  = peers_.at(id);
        live.timer_ = Loop::no_timer_;
        if (IsStopping()) {
            return;
        }
        if (++sequence_ == 0) {
            ++sequence_;
        }
        live.ping_ = sequence_;
        char token[kNumberSize]{};
        PutNumber(token, sequence_);
        if (const auto error = Send(id, Encode(Command::PING, {token, sizeof(token)}))) {
            Drop(id, error);
        } else {
            Timeout(live, server_options_.pong_timeout_, MakeError(Error::HEARTBEAT_TIMEOUT));
        }
    });
}

}  // namespace XOS::Comet::Detail
