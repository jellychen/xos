/**
 * @file task-queue-state.cc
 * @brief Maintains ready scheduling and shared cancellation state for task queues.
 */

#include "task-queue-state.h"
#include "task-dispatch.h"
#include "task-sequence-state.h"
#include "task-worker-context.h"

#include <iterator>
#include <utility>

namespace XOS::Common::Detail {

/**
 * @brief Find the first claim within a priority and shutdown class.
 * @param bucketIndex Index of the ordinary and sequenced work to inspect.
 * @return Borrowed task key or null if no eligible task exists.
 */
const TaskQueueState::Key* TaskQueueState::NextInBucket(std::size_t bucketIndex) const noexcept {
    const auto& bucket   = buckets_[bucketIndex];
    const auto  task     = bucket.tasks_.begin();
    const auto  sequence = bucket.ready_sequences_.begin();
    const Key*  key      = nullptr;
    if (task != bucket.tasks_.end()) {
        key = &task->first;
    }
    if (sequence != bucket.ready_sequences_.end() && (!key || sequence->first < *key)) {
        key = &sequence->first;
    }

    return key && CanDispatch(bucketIndex, key->first) ? key : nullptr;
}

/**
 * @brief Find the earliest deadline an idle worker needs to wait for.
 * @return First dispatchable key across priorities, or an empty value.
 */
std::optional<TaskQueueState::Key> TaskQueueState::NextDispatchable() const noexcept {
    const Key* earliest = nullptr;
    const auto limit    = closed_after_ ? dispatch_weights_.size() : buckets_.size();
    for (std::size_t index = 0; index < limit; ++index) {
        if (const auto* key = NextInBucket(index); key && (!earliest || *key < *earliest)) {
            earliest = key;
        }
    }
    return earliest ? std::optional(*earliest) : std::nullopt;
}

/**
 * @brief Choose the highest ready priority with credit left in its dispatch round.
 * @param now Monotonic instant used to determine which tasks are ready.
 * @return Selected task address or an empty value if every bucket is idle or delayed.
 */
std::optional<TaskQueueState::Address> TaskQueueState::SelectReady(
    TaskQueue::TimePoint now) noexcept {
    std::optional<Address> highest;
    std::optional<Address> selected;
    unsigned               readyPriorities = 0;
    for (auto index = dispatch_weights_.size(); index != 0;) {
        --index;
        auto        bucket = index;
        const auto* key    = NextInBucket(bucket);
        if (!closed_after_) {
            const auto other = index + dispatch_weights_.size();
            if (const auto* candidate = NextInBucket(other);
                candidate && (!key || *candidate < *key)) {
                bucket = other;
                key    = candidate;
            }
        }
        if (!key || key->first > now) {
            continue;
        }
        const Address address{static_cast<std::uint8_t>(bucket), *key};
        if (++readyPriorities == 1) {
            highest = address;
        }
        if (!selected && credits_[index] != 0) {
            selected = address;
        }
    }

    // An uncontested claim starts the next competition with a fresh round.
    if (readyPriorities <= 1) {
        credits_ = dispatch_weights_;
        return highest;
    }
    if (!selected) {
        credits_ = dispatch_weights_;
        selected = highest;
    }
    --credits_[selected->first % dispatch_weights_.size()];
    return selected;
}

/**
 * @brief Find the next excluded callback, including work on occupied sequences.
 * @return Selected callback or an empty value when only drainable work remains.
 */
std::optional<TaskQueueState::Address> TaskQueueState::NextDiscarded() const noexcept {
    std::optional<Address> boundary;
    for (std::size_t index = 0; index < buckets_.size(); ++index) {
        const auto& bucket   = buckets_[index];
        const auto  consider = [&](const auto& entries) {
            if (entries.empty()) {
                return;
            }
            // A retained last key implies the whole bucket is retained. Discard-all preserves
            // earliest-first cleanup and never has retained keys.
            const auto& key = (discard_ready_ ? entries.begin() : std::prev(entries.end()))->first;
            if (!CanDispatch(index, key.first) &&
                (!boundary || (discard_ready_ ? key < boundary->second : boundary->second < key))) {
                boundary = Address{static_cast<std::uint8_t>(index), key};
            }
        };
        consider(bucket.tasks_);
        consider(bucket.sequenced_tasks_);
    }
    return boundary;
}

/**
 * @brief Check active blockers and drainable work, including sequences currently occupied.
 * @return True if shutdown must still wait for this queue.
 */
bool TaskQueueState::HasShutdownWork() const noexcept {
    return shutdown_blocking_active_ != 0 || HasDrainableTasks();
}

/**
 * @brief Detect drainable callbacks regardless of whether their sequences are occupied.
 * @return True while closed workers may still have work to dispatch.
 */
bool TaskQueueState::HasDrainableTasks() const noexcept {
    for (std::size_t index = 0; index < dispatch_weights_.size(); ++index) {
        const auto& bucket = buckets_[index];
        if ((!bucket.tasks_.empty() && CanDispatch(index, bucket.tasks_.begin()->first.first)) ||
            (!bucket.sequenced_tasks_.empty() &&
             CanDispatch(index, bucket.sequenced_tasks_.begin()->first.first))) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Allow new dispatches only while the group has a base or compensated slot.
 * @param nextIncrease Earliest threshold worth checking again when the group is saturated.
 * @return True when one more callback can be claimed without exceeding the group limit.
 */
bool TaskQueueState::CanStartWorkerTask(
    std::optional<TaskQueue::TimePoint>& nextIncrease) const noexcept {
    if (max_compensation_ == 0 || active_workers_ < base_worker_limit_) {
        return true;
    }
    auto needed = active_workers_ - base_worker_limit_ + 1;
    if (needed > max_compensation_ || needed > blocking_workers_) {
        return false;
    }

    // Scan only annotated workers when a base slot is unavailable. Expired annotations
    // count immediately, while later ones provide a monotonic wake deadline for idle workers.
    const auto now = Deadline::Clock::now();
    for (const auto* blocker = blockers_; blocker; blocker = blocker->next_blocker_) {
        const auto due = blocker->compensation_at_;
        if (due <= now) {
            if (--needed == 0) {
                return true;
            }
        } else if (!nextIncrease || due < *nextIncrease) {
            nextIncrease = due;
        }
    }
    return false;
}

/**
 * @brief Move a callback out of its bucket while retaining the sequence for the caller.
 * @param address Bucket and key of the task to remove.
 * @return Detached work or an empty dispatch when the key is absent.
 */
TaskDispatch TaskQueueState::Remove(const Address& address) noexcept {
    const auto& [bucketIndex, key] = address;
    auto& bucket                   = buckets_[bucketIndex];
    auto& tasks                    = bucket.tasks_;
    auto& sequencedTasks           = bucket.sequenced_tasks_;
    auto  plain                    = tasks.begin();
    if (plain != tasks.end() && plain->first != key) {
        plain = tasks.find(key);
    }
    if (plain != tasks.end()) {
        TaskDispatch dispatch{std::move(plain->second.first), {}, plain->second.second};
        tasks.erase(plain);
        --pending_;
        return dispatch;
    }
    if (const auto sequenced = sequencedTasks.find(key); sequenced != sequencedTasks.end()) {
        const auto   behavior = sequenced->second.second->traits_.shutdown_behavior_;
        TaskDispatch dispatch{
            std::move(sequenced->second.first), std::move(sequenced->second.second), behavior};
        auto& sequence = *dispatch.sequence_;
        sequencedTasks.erase(sequenced);
        --pending_;
        sequence.pending_.erase(key);
        RefreshSequence(sequence);
        return dispatch;
    }
    return {};
}

/**
 * @brief Publish a ready key only for an idle sequence with pending work.
 * @param sequence Sequence whose pending keys or running state changed.
 */
void TaskQueueState::RefreshSequence(TaskSequenceState& sequence) noexcept {
    auto&      readySequences = buckets_[BucketFor(sequence.traits_)].ready_sequences_;
    const auto next           = sequence.pending_.begin();
    const auto eligible       = !sequence.running_ && next != sequence.pending_.end();
    if (sequence.ready_position_) {
        if (eligible && (*sequence.ready_position_)->first == *next) {
            // Appending or removing a non-head task leaves the existing wake decision valid.
            return;
        }
        sequence.reserved_node_ = readySequences.extract(*sequence.ready_position_);
        sequence.ready_position_.reset();
    }
    if (eligible) {
        sequence.reserved_node_.key() = *next;
        const auto inserted           = readySequences.insert(std::move(sequence.reserved_node_));
        sequence.ready_position_      = inserted.position;
    }
}

}  // namespace XOS::Common::Detail
