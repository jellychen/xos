/**
 * @file membership.cc
 * @brief Membership transitions, incarnation ordering and suspicion deadlines.
 */

#include "engine.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::Memberlist::Detail {

namespace {

// Upper bound for retained remote member records.
constexpr std::size_t kMemberLimit = 65536;
constexpr std::size_t kEventBytes  = 64 * 1024 * 1024;

/**
 * @brief Checks whether a state represents a participating member.
 * @param state Current state.
 * @return True for alive or suspected nodes.
 */
bool IsActive(State state) {
    return state == State::ALIVE || state == State::SUSPECT;
}

/**
 * @brief Computes the lower suspicion timeout for a cluster size.
 * @param config Configured interval and suspicion multiplier.
 * @param count Number of known nodes, including the local node.
 * @return Base suspicion duration.
 */
Clock::duration SuspicionMinimum(const Config& config, std::size_t count) {
    const auto probeInterval =
        config.probe_interval_.count() > 0 ? config.probe_interval_ : config.probe_timeout_;
    const auto scale = std::max(1.0, std::log10(static_cast<double>(count)));
    return std::chrono::duration_cast<Clock::duration>(
        probeInterval * (config.suspicion_multiplier_ * scale));
}

}

/**
 * @brief Checks for active members besides the local node.
 * @return True if at least one peer is eligible for a gossip send.
 */
bool Engine::HasOtherMembers() const {
    return std::ranges::any_of(members_, [&](const auto& entry) {
        return entry.first != config_.name_ && IsActive(entry.second.node_.state_);
    });
}

/**
 * @brief Chooses distinct peers by partial shuffling.
 * @param limit Maximum number of peers.
 * @param excluded Additional name to exclude.
 * @param includeDead Whether to include recently departed members.
 * @param now Time used to evaluate tombstone ages.
 * @return Random sample of the eligible members.
 */
std::vector<Node> Engine::SelectPeers(
    unsigned           limit,
    const std::string& excluded,
    bool               includeDead,
    Clock::time_point  now) {
    std::vector<const Node*> candidates;
    for (const auto& [name, record] : members_) {
        // Keep recently dead members eligible for gossip to allow refutation.
        if (name != config_.name_ && name != excluded &&
            (IsActive(record.node_.state_) ||
             (includeDead && now - record.changed_ < config_.gossip_to_dead_time_))) {
            candidates.push_back(&record.node_);
        }
    }

    std::vector<Node> selected;
    const auto        count = std::min<std::size_t>(limit, candidates.size());
    selected.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        std::uniform_int_distribution<std::size_t> distribution(index, candidates.size() - 1);
        std::swap(candidates[index], candidates[distribution(random_)]);
        selected.push_back(*candidates[index]);
    }
    return selected;
}

/**
 * @brief Delivers notifications through the bounded application queue.
 * @param event Event moved into the queue.
 */
void Engine::Emit(Event&& event) {
    const auto size =
        event.payload_.size() + event.node_.metadata_.size() + event.node_.name_.size();
    if (events_.size() < config_.event_limit_ && size <= kEventBytes - event_bytes_) {
        events_.push_back(std::move(event));
        event_bytes_ += size;
    }
}

/**
 * @brief Turns expired suspicions into dead reports and reaps old tombstones.
 * @param now Current monotonic time.
 */
void Engine::TickMembership(Clock::time_point now) {
    const auto retain = std::max(config_.gossip_to_dead_time_, config_.dead_node_reclaim_time_);
    for (auto entry = members_.begin(); entry != members_.end();) {
        auto&      record = entry->second;
        const auto state  = record.node_.state_;
        if (state == State::SUSPECT && now >= record.deadline_) {
            ApplyDead(record.node_, config_.name_, now);
        } else if (
            !IsActive(state) && entry->first != config_.name_ && now - record.changed_ > retain) {
            entry = members_.erase(entry);
            continue;
        }
        ++entry;
    }
}

/**
 * @brief Merges a fresh alive advertisement or reports a conflicting name.
 * @param node Incoming node advertisement.
 * @param now Local receipt time.
 */
void Engine::ApplyAlive(const Node& node, Clock::time_point now) {
    if (node.name_.empty() || node.address_.size_ == 0 || node.address_.port_ == 0 ||
        (config_.allow_address_ && !config_.allow_address_(node.address_)) ||
        (config_.allow_alive_ && !config_.allow_alive_(node))) {
        return;
    }

    const auto existing        = members_.find(node.name_);
    bool       joined          = existing == members_.end();
    bool       metadataChanged = false;
    if (!joined) {
        auto& current = existing->second;
        if (node.name_ == config_.name_) {
            if (!left_ && node.address_ != current.node_.address_) {
                Emit({EventKind::CONFLICT, node, {}, {}, false});
            } else if (
                !left_ && (node.incarnation_ > current.node_.incarnation_ ||
                           (node.incarnation_ == current.node_.incarnation_ &&
                            (node.metadata_ != current.node_.metadata_ ||
                             node.versions_ != current.node_.versions_)))) {
                Refute(node.incarnation_, now);
            }
            return;
        }

        joined                   = !IsActive(current.node_.state_);
        const bool addressChange = node.address_ != current.node_.address_;
        if (addressChange) {
            const bool reclaim = current.node_.state_ == State::DEAD &&
                                 config_.dead_node_reclaim_time_.count() > 0 &&
                                 now - current.changed_ >= config_.dead_node_reclaim_time_;
            if (current.node_.state_ != State::LEFT && !reclaim) {
                Emit({EventKind::CONFLICT, node, {}, {}, false});
                return;
            }
        }
        if (node.incarnation_ <= current.node_.incarnation_ && !addressChange) {
            return;
        }
        metadataChanged      = node.metadata_ != current.node_.metadata_;
        const auto changed   = current.node_.state_ == State::ALIVE ? current.changed_ : now;
        current              = {node, changed, {}, {}, 0};
        current.node_.state_ = State::ALIVE;
    } else {
        if (members_.size() >= kMemberLimit) {
            return;
        }
        members_.emplace(node.name_, MemberRecord{node, now, {}, {}, 0});
    }

    WireMessage message{};
    message.type_ = MessageType::ALIVE;
    message.node_ = node;
    Queue(message, node.name_);
    if (joined || metadataChanged) {
        Emit({joined ? EventKind::JOIN : EventKind::UPDATE, node, {}, {}, false});
    }
}

/**
 * @brief Starts a suspicion timer or shortens it using a distinct confirmation.
 * @param node Suspected name and incarnation.
 * @param from Name of the member reporting the suspicion.
 * @param now Current monotonic time.
 */
void Engine::ApplySuspect(const Node& node, const std::string& from, Clock::time_point now) {
    const auto current = members_.find(node.name_);
    if (current == members_.end() || from.empty()) {
        return;
    }
    auto& record = current->second;
    if (!IsActive(record.node_.state_) || node.incarnation_ < record.node_.incarnation_) {
        return;
    }
    if (node.name_ == config_.name_) {
        if (!left_) {
            Refute(node.incarnation_, now);
        }
        return;
    }

    const auto minimum = SuspicionMinimum(config_, members_.size());
    const auto maximum = minimum * config_.suspicion_max_multiplier_;
    if (record.node_.state_ == State::ALIVE || node.incarnation_ > record.node_.incarnation_) {
        // Count only confirmations beyond the member that started the suspicion.
        const auto desired =
            config_.suspicion_multiplier_ > 2 ? config_.suspicion_multiplier_ - 2 : 0;
        record.required_          = members_.size() - 2 >= desired ? desired : 0;
        record.node_.state_       = State::SUSPECT;
        record.node_.incarnation_ = node.incarnation_;
        record.changed_           = now;
        record.deadline_          = now + (record.required_ == 0 ? minimum : maximum);
        record.confirmations_.clear();
        record.confirmations_.insert(from);
    } else {
        if (record.required_ == 0 || record.confirmations_.size() > record.required_ ||
            !record.confirmations_.insert(from).second) {
            return;
        }
        const double confidence = std::log(static_cast<double>(record.confirmations_.size())) /
                                  std::log(1.0 + record.required_);
        const auto remaining =
            std::chrono::duration_cast<Clock::duration>(maximum - (maximum - minimum) * confidence);
        record.deadline_ = std::min(record.deadline_, record.changed_ + remaining);
    }

    WireMessage message{};
    message.type_ = MessageType::SUSPECT;
    message.node_ = record.node_;
    message.from_ = from;
    Queue(message, node.name_);
}

/**
 * @brief Applies a confirmed failure or explicit departure to a known member.
 * @param node Name and incarnation affected by the report.
 * @param from Report author. A self-report represents voluntary departure.
 * @param now Current monotonic time.
 */
void Engine::ApplyDead(const Node& node, const std::string& from, Clock::time_point now) {
    const auto current = members_.find(node.name_);
    if (current == members_.end() || from.empty()) {
        return;
    }
    auto& record = current->second;
    if (node.incarnation_ < record.node_.incarnation_ || !IsActive(record.node_.state_)) {
        return;
    }
    if (node.name_ == config_.name_) {
        if (!left_) {
            Refute(node.incarnation_, now);
        }
        return;
    }

    record.node_.incarnation_ = node.incarnation_;
    record.node_.state_       = node.name_ == from ? State::LEFT : State::DEAD;
    record.changed_           = now;
    record.confirmations_.clear();
    WireMessage message{};
    message.type_ = MessageType::DEAD;
    message.node_ = record.node_;
    message.from_ = from;
    Queue(message, node.name_);
    Emit({EventKind::LEAVE, record.node_, {}, {}, false});
}

/**
 * @brief Counters a conflicting local report with a larger alive incarnation.
 * @param incarnation Incarnation reported by the other peer.
 * @param now Local receipt time.
 */
void Engine::Refute(std::uint32_t incarnation, Clock::time_point now) {
    auto&      self    = Self();
    const auto version = std::max(self.node_.incarnation_, incarnation);
    if (version == std::numeric_limits<std::uint32_t>::max()) {
        return;
    }
    self.node_.incarnation_ = version + 1;
    self.changed_           = now;
    health_                 = std::min(health_ + 1, config_.awareness_max_multiplier_ - 1);

    WireMessage message{};
    message.type_ = MessageType::ALIVE;
    message.node_ = self.node_;
    Queue(message, config_.name_);
}

/**
 * @brief Checks that active participants understand each peer's wire and delegate versions.
 * @param message Incoming push/pull snapshot.
 * @return True when all participants agree, and any join gate accepts the snapshot.
 */
bool Engine::ValidateMerge(const WireMessage& message) const {
    std::uint8_t coreMin     = 0;
    std::uint8_t coreMax     = 255;
    std::uint8_t delegateMin = 0;
    std::uint8_t delegateMax = 255;
    const auto   observe     = [&](const Node& node) {
        if (node.state_ != State::ALIVE || node.versions_[1] == 0) {
            return;
        }
        coreMin     = std::max(coreMin, node.versions_[0]);
        coreMax     = std::min(coreMax, node.versions_[1]);
        delegateMin = std::max(delegateMin, node.versions_[3]);
        delegateMax = std::min(delegateMax, node.versions_[4]);
    };
    for (const auto& [name, record] : members_) {
        observe(record.node_);
    }
    for (const auto& node : message.nodes_) {
        observe(node);
    }

    const auto supports = [&](const Node& node) {
        const auto core = node.versions_[2] == 0 ? 1 : node.versions_[2];
        return core >= coreMin && core <= coreMax && node.versions_[5] >= delegateMin &&
               node.versions_[5] <= delegateMax;
    };
    if (!std::ranges::all_of(message.nodes_, supports) ||
        !std::ranges::all_of(
            members_, [&](const auto& item) { return supports(item.second.node_); })) {
        return false;
    }
    return !message.join_ || !config_.allow_merge_ || config_.allow_merge_(message.nodes_);
}

/**
 * @brief Merges one accepted snapshot using membership transition rules.
 * @param message Incoming push/pull snapshot.
 * @param from Source endpoint for remote state notifications.
 * @param now Time to apply the snapshot.
 */
void Engine::Merge(const WireMessage& message, const Address& from, Clock::time_point now) {
    for (auto node : message.nodes_) {
        // Version 1 snapshots without a port use the receiver's configured bind port.
        if (config_.protocol_version_ == 1 || node.address_.port_ == 0) {
            node.address_.port_ =
                config_.bind_.port_ != 0 ? config_.bind_.port_ : Self().node_.address_.port_;
        }
        switch (node.state_) {
        case State::ALIVE:   ApplyAlive(node, now); break;
        case State::LEFT:    ApplyDead(node, node.name_, now); break;
        case State::SUSPECT:
        case State::DEAD:    ApplySuspect(node, config_.name_, now); break;
        }
    }
    if (!message.bytes_.empty()) {
        Emit({EventKind::REMOTE_STATE, {}, from, message.bytes_, message.join_});
    }
}

}
