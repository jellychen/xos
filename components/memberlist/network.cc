/**
 * @file network.cc
 * @brief Gossip retransmission, TCP anti-entropy and transport event dispatch.
 */

#include "engine.h"

#include <algorithm>
#include <cmath>

namespace XOS::Memberlist::Detail {

namespace {

// Bounds for transport work, stored partial streams and compound messages.
constexpr std::size_t kStreamCount = 256;
constexpr std::size_t kBufferLimit = 64 * 1024 * 1024;
constexpr unsigned    kPartsLimit  = 255;

/**
 * @brief Computes the allowed retransmissions per broadcast.
 * @param config Local gossip tuning.
 * @param members Number of known members.
 * @return Retransmission limit for this cluster size.
 */
unsigned Retransmissions(const Config& config, std::size_t members) {
    return config.retransmit_multiplier_ *
           static_cast<unsigned>(std::ceil(std::log10(static_cast<double>(members + 1))));
}

}

/**
 * @brief Queues one announcement or user broadcast.
 * @param message Wire payload.
 * @param key Name of a replaceable membership announcement.
 * @param completion Optional observer of the transmissions.
 */
void Engine::Queue(
    const WireMessage&                 message,
    const std::string&                 key,
    const std::shared_ptr<Completion>& completion) {
    if (!key.empty()) {
        const auto previous = std::ranges::find(broadcasts_, key, &BroadcastRecord::name_);
        if (previous != broadcasts_.end()) {
            CompleteError(previous->completion_, std::errc::operation_canceled);
            broadcasts_.erase(previous);
        }
    }
    if (broadcasts_.size() >= config_.broadcast_limit_) {
        // Keep local state changes ahead of queued application traffic when possible.
        auto victim = std::ranges::find(broadcasts_, std::string{}, &BroadcastRecord::name_);
        if (victim == broadcasts_.end()) {
            victim = broadcasts_.begin();
        }
        CompleteError(victim->completion_, std::errc::no_buffer_space);
        broadcasts_.erase(victim);
    }
    broadcasts_.push_back({key, Encode(message, false), completion, 0});
}

/**
 * @brief Sends gossip and starts periodic state synchronization.
 * @param now Current monotonic time.
 */
void Engine::TickGossip(Clock::time_point now) {
    if (now >= next_gossip_) {
        const bool enabled = config_.gossip_interval_.count() != 0;
        next_gossip_       = enabled ? now + config_.gossip_interval_ : Clock::time_point::max();
        if (!broadcasts_.empty()) {
            for (const auto& node : SelectPeers(config_.gossip_nodes_, {}, true, now)) {
                const auto error = SendEncoded(node.address_, {}, true);
                static_cast<void>(error);
            }
        }
    }
    if (left_ || now < next_push_pull_) {
        return;
    }

    // Cluster size increases the period rather than increasing global TCP exchange load.
    const auto ratio = static_cast<double>(members_.size()) / 32.0;
    const auto scale = ratio <= 1.0 ? 1 : 1 + static_cast<int>(std::ceil(std::log2(ratio)));
    next_push_pull_  = now + config_.push_pull_interval_ * scale;
    const auto peers = SelectPeers(1, {}, false, now);
    if (!peers.empty()) {
        Dial(peers.front().address_, Snapshot(false), now + config_.tcp_timeout_);
    }
}

/**
 * @brief Encodes and sends a UDP control or user message.
 * @param target Remote endpoint.
 * @param message Wire fields to serialize.
 * @param piggyback Whether to include pending broadcasts in the datagram.
 * @return Transport error or success.
 */
std::error_code
Engine::SendPacket(const Address& target, const WireMessage& message, bool piggyback) {
    return SendEncoded(target, Encode(message, false), piggyback);
}

/**
 * @brief Fits bounded broadcast records beside an existing datagram if possible.
 * @param target Destination endpoint.
 * @param message Owned primary message, empty for gossip-only sends.
 * @param piggyback Whether this send may consume queued broadcasts.
 * @return Send status.
 */
std::error_code Engine::SendEncoded(const Address& target, Bytes&& message, bool piggyback) {
    std::vector<BroadcastRecord*> selected;
    if (piggyback && !broadcasts_.empty()) {
        const std::size_t encryption = config_.keys_.empty() || !config_.verify_outgoing_ ? 0 : 45;
        const std::size_t framing    = 2 + config_.label_.size() + 5 + encryption;
        const auto        used       = framing + 2 + (message.empty() ? 0 : message.size() + 2);
        auto remaining = config_.udp_buffer_size_ > used ? config_.udp_buffer_size_ - used : 0;
        std::vector<BroadcastRecord*> ordered;
        ordered.reserve(broadcasts_.size());
        for (auto& advertisement : broadcasts_) {
            ordered.push_back(&advertisement);
        }
        std::stable_sort(ordered.begin(), ordered.end(), [](const auto* left, const auto* right) {
            if (left->sent_ != right->sent_) {
                return left->sent_ < right->sent_;
            }
            return left->bytes_.size() > right->bytes_.size();
        });

        WireMessage compound{};
        compound.type_ = MessageType::COMPOUND;
        for (auto* entry : ordered) {
            const auto required = entry->bytes_.size() + 2;
            if (required > remaining) {
                continue;
            }
            if (selected.size() + (message.empty() ? 0 : 1) >= kPartsLimit) {
                break;
            }
            selected.push_back(entry);
            remaining -= required;
        }
        if (!selected.empty()) {
            if (!message.empty()) {
                compound.messages_.push_back(std::move(message));
            }
            for (const auto* entry : selected) {
                compound.messages_.push_back(entry->bytes_);
            }
            message = Encode(compound, false);
        }
    }
    if (message.empty()) {
        return {};
    }

    auto bytes = Wrap(std::move(message), config_, false, false);
    if (bytes.empty()) {
        return std::make_error_code(std::errc::io_error);
    }
    if (bytes.size() > config_.udp_buffer_size_) {
        return std::make_error_code(std::errc::message_size);
    }
    const auto error = transport_->Send(target, bytes);
    if (!error && !selected.empty()) {
        // A failed socket write must leave the broadcasts queued for a later peer.
        for (auto* entry : selected) {
            ++entry->sent_;
        }
        const auto limit = Retransmissions(config_, members_.size());
        std::erase_if(broadcasts_, [&](const auto& entry) {
            if (entry.sent_ < limit) {
                return false;
            }
            CompleteError(entry.completion_, {});
            return true;
        });
    }
    return error;
}

/**
 * @brief Starts a TCP request and records the expected response shape.
 * @param target Remote server.
 * @param message Message to serialize and send.
 * @param deadline Deadline for connect, write and response.
 * @param completion Optional user operation waiting for the result.
 * @param error Optional destination for immediate failure.
 * @return Assigned transport stream, or zero on failure.
 */
StreamId Engine::Dial(
    const Address&                     target,
    const WireMessage&                 message,
    Clock::time_point                  deadline,
    const std::shared_ptr<Completion>& completion,
    std::error_code*                   error) {
    std::error_code status;
    if (streams_.size() >= kStreamCount) {
        if (error != nullptr) {
            *error = std::make_error_code(std::errc::no_buffer_space);
        }
        return 0;
    }
    auto raw = Encode(message, true);
    if (raw.size() > kMaxExpandedBytes) {
        if (error != nullptr) {
            *error = std::make_error_code(std::errc::message_size);
        }
        return 0;
    }
    auto bytes = Wrap(std::move(raw), config_, true, false);
    if (bytes.empty() || bytes.size() > kMaxStreamBytes) {
        if (error != nullptr) {
            *error =
                std::make_error_code(bytes.empty() ? std::errc::io_error : std::errc::message_size);
        }
        return 0;
    }
    const auto id = transport_->Dial(target, std::move(bytes), deadline, status);
    if (error != nullptr) {
        *error = id == 0 && !status ? std::make_error_code(std::errc::io_error) : status;
    }
    if (id != 0) {
        streams_.emplace(
            id,
            PendingStream{
                {},
                deadline,
                completion,
                message.sequence_,
                true,
                message.type_ == MessageType::USER,
                message.join_});
    }
    return id;
}

/**
 * @brief Serializes the current node table and application snapshot.
 * @param joining Whether this message is part of a seed join.
 * @return State exchange record.
 */
WireMessage Engine::Snapshot(bool joining) const {
    WireMessage snapshot{};
    snapshot.type_  = MessageType::PUSH_PULL;
    snapshot.join_  = joining;
    snapshot.bytes_ = config_.local_state_;
    snapshot.nodes_.reserve(members_.size());
    for (const auto& [name, record] : members_) {
        snapshot.nodes_.push_back(record.node_);
    }
    return snapshot;
}

/**
 * @brief Dispatches one transport event and assembles partial TCP frames.
 * @param packet Data, write completion or closed notification.
 * @param now Timestamp for state transitions and probe accounting.
 */
void Engine::HandlePacket(Packet&& packet, Clock::time_point now) {
    if ((packet.kind_ == PacketKind::DATAGRAM || packet.kind_ == PacketKind::DATA) &&
        config_.allow_address_ && !config_.allow_address_(packet.from_)) {
        if (packet.stream_ != 0) {
            FinishStream(packet.stream_, std::make_error_code(std::errc::permission_denied));
        }
        return;
    }
    if (packet.kind_ == PacketKind::DATAGRAM) {
        if (packet.bytes_.size() > 65535) {
            return;
        }
        ParseError status;
        const auto message = Unwrap(packet.bytes_, config_, false, false, status);
        if (status == ParseError::NONE) {
            HandleDatagram(message, packet.from_, now, 0);
        }
        return;
    }

    auto existing = streams_.find(packet.stream_);
    if (packet.kind_ == PacketKind::CLOSED) {
        if (existing != streams_.end()) {
            const auto error = packet.error_ ? packet.error_
                                             : std::make_error_code(
                                                   now >= existing->second.deadline_
                                                       ? std::errc::timed_out
                                                       : std::errc::connection_reset);
            FinishStream(packet.stream_, error);
        }
        return;
    }
    if (packet.kind_ == PacketKind::WRITTEN) {
        if (existing != streams_.end() && existing->second.user_) {
            FinishStream(packet.stream_, {});
        }
        return;
    }
    if (packet.stream_ == 0 || packet.bytes_.empty()) {
        return;
    }
    if (existing == streams_.end()) {
        if (streams_.size() >= kStreamCount) {
            transport_->Close(packet.stream_);
            return;
        }
        existing =
            streams_
                .emplace(
                    packet.stream_,
                    PendingStream{{}, now + config_.tcp_timeout_, {}, 0, false, false, false})
                .first;
    }

    // Cap both each incoming frame and the total partial input retained across connections.
    std::size_t buffered = packet.bytes_.size();
    for (const auto& [id, stream] : streams_) {
        buffered += stream.bytes_.size();
    }
    auto& stream = existing->second;
    if (packet.bytes_.size() > kMaxStreamBytes + 512 - stream.bytes_.size() ||
        buffered > kBufferLimit) {
        FinishStream(packet.stream_, std::make_error_code(std::errc::message_size));
        return;
    }
    if (stream.bytes_.empty()) {
        stream.bytes_ = std::move(packet.bytes_);
    } else {
        stream.bytes_.insert(stream.bytes_.end(), packet.bytes_.begin(), packet.bytes_.end());
    }
    ParseError status;
    const auto message = Unwrap(stream.bytes_, config_, true, stream.outbound_, status);
    if (status == ParseError::NONE) {
        HandleStream(message, packet.from_, packet.stream_, now);
    } else if (status == ParseError::INVALID) {
        FinishStream(packet.stream_, std::make_error_code(std::errc::protocol_error));
    }
}

/**
 * @brief Processes one decoded UDP command.
 * @param message Validated wire message.
 * @param from Remote socket address.
 * @param now Receipt time.
 * @param depth Nesting limit for compound commands.
 */
void Engine::HandleDatagram(
    const WireMessage& message,
    const Address&     from,
    Clock::time_point  now,
    unsigned           depth) {
    switch (message.type_) {
    case MessageType::ALIVE: {
        auto node = message.node_;
        if (config_.protocol_version_ == 1 || node.address_.port_ == 0) {
            node.address_.port_ =
                config_.bind_.port_ != 0 ? config_.bind_.port_ : Self().node_.address_.port_;
        }
        ApplyAlive(node, now);
        break;
    }
    case MessageType::SUSPECT:  ApplySuspect(message.node_, message.from_, now); break;
    case MessageType::DEAD:     ApplyDead(message.node_, message.from_, now); break;
    case MessageType::PING:
    case MessageType::INDIRECT:
    case MessageType::ACK:
    case MessageType::NACK:     HandleProbe(message, from, now); break;
    case MessageType::USER:     Emit({EventKind::MESSAGE, {}, from, message.bytes_, false}); break;
    case MessageType::COMPOUND:
        if (depth < 2) {
            for (const auto& part : message.messages_) {
                ParseError status;
                const auto embedded = Decode(part, false, status);
                if (status == ParseError::NONE) {
                    HandleDatagram(embedded, from, now, depth + 1);
                }
            }
        }
        break;
    default: break;
    }
}

/**
 * @brief Handles the request or reply associated with a complete TCP frame.
 * @param message Decoded stream message.
 * @param from Socket peer.
 * @param id Live connection identifier.
 * @param now Timestamp to apply protocol changes.
 */
void Engine::HandleStream(
    const WireMessage& message,
    const Address&     from,
    StreamId           id,
    Clock::time_point  now) {
    const auto  existing   = streams_.find(id);
    const auto& connection = existing->second;
    if (connection.outbound_) {
        if (connection.sequence_ != 0 && message.type_ == MessageType::ACK &&
            connection.sequence_ == message.sequence_) {
            const auto sequence = connection.sequence_;
            FinishStream(id, {});
            if (auto probe = probes_.find(sequence); probe != probes_.end()) {
                probe->second.stream_ = 0;
                FinishProbe(sequence, &message.bytes_, now);
            }
        } else if (
            connection.sequence_ == 0 && !connection.user_ &&
            message.type_ == MessageType::PUSH_PULL && ValidateMerge(message)) {
            Merge(message, from, now);
            FinishStream(id, {});
        } else {
            FinishStream(id, std::make_error_code(std::errc::protocol_error));
        }
        return;
    }

    WireMessage response{};
    if (message.type_ == MessageType::PUSH_PULL) {
        if (!ValidateMerge(message)) {
            response.type_ = MessageType::REMOTE_ERR;
            response.from_ = "incompatible memberlist state";
        } else {
            // Send the snapshot as it existed before merging the request.
            response = Snapshot(message.join_);
            Merge(message, from, now);
        }
    } else if (
        message.type_ == MessageType::PING &&
        (message.node_.name_.empty() || message.node_.name_ == config_.name_)) {
        response.type_     = MessageType::ACK;
        response.sequence_ = message.sequence_;
    } else {
        if (message.type_ == MessageType::USER) {
            Emit({EventKind::MESSAGE, {}, from, message.bytes_, false});
        }
        FinishStream(id, {});
        return;
    }

    auto raw = Encode(response, true);
    streams_.erase(existing);
    if (raw.size() > kMaxExpandedBytes ||
        !transport_->Reply(id, Wrap(std::move(raw), config_, true, true))) {
        transport_->Close(id);
    }
}

/**
 * @brief Erases TCP state and notifies the initiating operation if one exists.
 * @param id TCP connection identifier.
 * @param error Failure status or zero.
 */
void Engine::FinishStream(StreamId id, const std::error_code& error) {
    const auto existing = streams_.find(id);
    if (existing != streams_.end()) {
        if (existing->second.join_) {
            CompleteJoin(existing->second.completion_, error);
        } else {
            Result result;
            result.error_ = error;
            Complete(existing->second.completion_, std::move(result));
        }
        streams_.erase(existing);
    }
    transport_->Close(id);
}

/**
 * @brief Closes all expired protocol stream records.
 * @param now Current monotonic time.
 */
void Engine::TickStreams(Clock::time_point now) {
    for (auto entry = streams_.begin(); entry != streams_.end();) {
        const auto current = entry++;
        if (now >= current->second.deadline_) {
            FinishStream(current->first, std::make_error_code(std::errc::timed_out));
        }
    }
}

}
