/**
 * @file probe.cc
 * @brief Direct, indirect, relayed and TCP failure probes.
 */

#include "engine.h"

#include <algorithm>

namespace XOS::Memberlist::Detail {

namespace {

// Explicit, automatic and relayed probes share one bounded sequence table.
constexpr std::size_t kProbeLimit = 1024;

/**
 * @brief Selects the memberlist source address or datagram origin.
 * @param advertised Source fields supplied by the requester.
 * @param from Actual source of the UDP packet.
 * @return Endpoint used for the reply.
 */
const Address& ReplyAddress(const Address& advertised, const Address& from) {
    return advertised.size_ != 0 && advertised.port_ != 0 ? advertised : from;
}

/**
 * @brief Builds a direct probe carrying the local advertised reply endpoint.
 * @param self Local node supplying origin fields.
 * @param target Target name, which may be empty.
 * @param sequence Probe identifier.
 * @return Wire ping.
 */
WireMessage MakePing(const Node& self, const Node& target, std::uint32_t sequence) {
    WireMessage message{};
    message.type_       = MessageType::PING;
    message.node_.name_ = target.name_;
    message.source_     = self.address_;
    message.from_       = self.name_;
    message.sequence_   = sequence;
    return message;
}

}

/**
 * @brief Selects a fresh sequence number, including after unsigned wraparound.
 * @return Nonzero sequence absent from the in-flight table.
 */
std::uint32_t Engine::NextSequence() {
    while (next_sequence_ == 0 || probes_.contains(next_sequence_)) {
        ++next_sequence_;
    }
    return next_sequence_++;
}

/**
 * @brief Schedules a direct UDP probe and records its escalation deadline.
 * @param node Target advertisement.
 * @param now Start time.
 * @param deadline Latest acceptable response.
 * @param completion Application completion when this is an explicit ping.
 * @return Initial socket send status.
 */
std::error_code Engine::BeginProbe(
    const Node&                        node,
    Clock::time_point                  now,
    Clock::time_point                  deadline,
    const std::shared_ptr<Completion>& completion) {
    const auto      sequence = NextSequence();
    auto            message  = MakePing(Self().node_, node, sequence);
    std::error_code error;

    if (node.state_ == State::SUSPECT) {
        // Buddy notification gives the suspected peer the report it needs to refute.
        WireMessage suspect{};
        suspect.type_ = MessageType::SUSPECT;
        suspect.node_ = node;
        suspect.from_ = config_.name_;
        WireMessage compound{};
        compound.type_     = MessageType::COMPOUND;
        compound.messages_ = {Encode(message, false), Encode(suspect, false)};
        error              = SendPacket(node.address_, compound, false);
    } else {
        error = SendPacket(node.address_, message, true);
    }
    if (error && completion) {
        return error;
    }

    Probe pending{};
    pending.target_  = node;
    pending.started_ = now;
    pending.direct_until_ =
        completion ? deadline : std::min(deadline, now + config_.probe_timeout_);
    pending.deadline_   = deadline;
    pending.completion_ = completion;
    probes_.emplace(sequence, std::move(pending));
    return error;
}

/**
 * @brief Starts randomized indirect probes and TCP fallback after the direct deadline.
 * @param probe Current automatic probe.
 * @param sequence Sequence number used by forwarded acknowledgements.
 * @param now Current monotonic time.
 */
void Engine::BeginIndirect(Probe& probe, std::uint32_t sequence, Clock::time_point now) {
    probe.indirect_ = true;
    for (const auto& helper :
         SelectPeers(config_.indirect_checks_, probe.target_.name_, false, now)) {
        if (helper.state_ != State::ALIVE) {
            continue;
        }
        auto message    = MakePing(Self().node_, probe.target_, sequence);
        message.type_   = MessageType::INDIRECT;
        message.target_ = probe.target_.address_;
        message.nack_   = helper.versions_[1] >= 4;
        if (!SendPacket(helper.address_, message, true)) {
            probe.helpers_.push_back(helper.address_);
            if (message.nack_) {
                probe.expected_nacks_.push_back(helper.address_);
            }
        }
    }
    if (config_.enable_tcp_pings_ && probe.target_.versions_[1] >= 3) {
        probe.stream_ = Dial(
            probe.target_.address_,
            MakePing(Self().node_, probe.target_, sequence),
            probe.deadline_);
    }
}

/**
 * @brief Handles requests and correlates acknowledgements with known probes.
 * @param message Wire probe command.
 * @param from Source of the datagram.
 * @param now Observation time.
 */
void Engine::HandleProbe(const WireMessage& message, const Address& from, Clock::time_point now) {
    if (message.type_ == MessageType::PING) {
        if (!message.node_.name_.empty() && message.node_.name_ != config_.name_) {
            return;
        }
        WireMessage response{};
        response.type_     = MessageType::ACK;
        response.sequence_ = message.sequence_;
        response.bytes_    = config_.ack_payload_;
        const auto error   = SendPacket(ReplyAddress(message.source_, from), response, true);
        static_cast<void>(error);
        return;
    }
    if (message.type_ == MessageType::INDIRECT) {
        auto target = message.target_;
        if (target.port_ == 0 || config_.protocol_version_ == 1) {
            target.port_ = Self().node_.address_.port_;
        }
        if (target.size_ == 0 || probes_.size() >= kProbeLimit ||
            (config_.allow_address_ && !config_.allow_address_(target))) {
            return;
        }

        const auto sequence = NextSequence();
        Probe      pending{};
        pending.target_.name_    = message.node_.name_;
        pending.target_.address_ = target;
        pending.requester_       = ReplyAddress(message.source_, from);
        pending.started_         = now;
        pending.deadline_        = now + config_.probe_timeout_;
        pending.direct_until_    = pending.deadline_;
        pending.relay_           = message.sequence_;
        pending.nack_            = message.nack_;
        const auto error =
            SendPacket(target, MakePing(Self().node_, pending.target_, sequence), true);
        static_cast<void>(error);
        probes_.emplace(sequence, std::move(pending));
        return;
    }

    const auto existing = probes_.find(message.sequence_);
    if (existing == probes_.end()) {
        return;
    }
    auto& probe = existing->second;
    if (message.type_ == MessageType::ACK) {
        // An indirect ACK must come from the real target or a selected relay.
        if (from == probe.target_.address_ ||
            std::ranges::find(probe.helpers_, from) != probe.helpers_.end()) {
            FinishProbe(message.sequence_, &message.bytes_, now);
        }
    } else if (
        message.type_ == MessageType::NACK &&
        std::ranges::find(probe.expected_nacks_, from) != probe.expected_nacks_.end() &&
        std::ranges::find(probe.nacks_, from) == probe.nacks_.end()) {
        probe.nacks_.push_back(from);
    }
}

/**
 * @brief Delivers an acknowledgement or applies the probe's failure policy.
 * @param sequence In-flight probe identifier.
 * @param payload Acknowledgement payload, or null on timeout.
 * @param now Result timestamp.
 */
void Engine::FinishProbe(std::uint32_t sequence, const Bytes* payload, Clock::time_point now) {
    const auto existing = probes_.find(sequence);
    if (existing == probes_.end()) {
        return;
    }
    auto probe = std::move(existing->second);
    probes_.erase(existing);
    if (probe.stream_ != 0) {
        FinishStream(probe.stream_, {});
    }

    if (probe.relay_) {
        if (payload != nullptr || probe.nack_) {
            WireMessage response{};
            response.type_     = payload != nullptr ? MessageType::ACK : MessageType::NACK;
            response.sequence_ = *probe.relay_;
            const auto error   = SendPacket(probe.requester_, response, true);
            static_cast<void>(error);
        }
        return;
    }
    if (probe.completion_) {
        Result result;
        if (payload != nullptr) {
            result.round_trip_ = now - probe.started_;
            result.payload_    = *payload;
        } else {
            result.error_ = std::make_error_code(std::errc::timed_out);
        }
        Complete(probe.completion_, std::move(result));
        return;
    }

    if (payload != nullptr) {
        if (health_ > 0) {
            --health_;
        }
    } else {
        const auto missed =
            static_cast<unsigned>(probe.expected_nacks_.size() - probe.nacks_.size());
        const auto penalty = probe.expected_nacks_.empty() ? 1U : missed;
        health_            = std::min(health_ + penalty, config_.awareness_max_multiplier_ - 1);
        ApplySuspect(probe.target_, config_.name_, now);
    }
}

/**
 * @brief Escalates probing through helpers and selects a new target each period.
 * @param now Current monotonic time.
 */
void Engine::TickProbes(Clock::time_point now) {
    for (auto entry = probes_.begin(); entry != probes_.end();) {
        const auto current = entry++;
        auto&      probe   = current->second;
        if (now >= probe.deadline_) {
            FinishProbe(current->first, nullptr, now);
        } else if (!probe.indirect_ && now >= probe.direct_until_) {
            BeginIndirect(probe, current->first, now);
        }
    }
    if (left_ || now < next_probe_) {
        return;
    }

    // Rotate through the ordered node table so every active peer gets probed.
    const auto interval = config_.probe_interval_ * (health_ + 1);
    next_probe_         = now + interval;
    if (probes_.size() >= kProbeLimit || members_.size() < 2) {
        return;
    }
    auto candidate = members_.upper_bound(probe_cursor_);
    for (std::size_t index = 0; index < members_.size(); ++index) {
        if (candidate == members_.end()) {
            candidate = members_.begin();
        }
        const auto& node = candidate->second.node_;
        if (node.name_ != config_.name_ &&
            (node.state_ == State::ALIVE || node.state_ == State::SUSPECT)) {
            probe_cursor_       = node.name_;
            const auto deadline = now + std::max(interval, config_.probe_timeout_);
            const auto error    = BeginProbe(node, now, deadline);
            static_cast<void>(error);
            break;
        }
        ++candidate;
    }
}

}
