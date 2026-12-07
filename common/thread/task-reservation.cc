/**
 * @file task-reservation.cc
 * @brief Reserves callback capacity and publishes work in queue acceptance order.
 */

#include "task-reservation.h"

#include <limits>
#include <utility>

namespace XOS::Common::Detail {

/**
 * @brief Preallocate the indexed task and, for a pooled sequence, its pending key.
 * @param runner Destination sequence that is executing the caller.
 * @param task Callback transferred only on acceptance.
 * @return Reservation or the reason the task was rejected.
 */
Result<TaskReservation, std::errc> TaskReservation::Reserve(
    const SequencedTaskRunner&  runner,
    SequencedTaskRunner::Task&& task) {
    using ReserveResult = Result<TaskReservation, std::errc>;
    const auto state    = runner.queue_.lock();
    if (!state) {
        return ReserveResult::Failure(std::errc::operation_canceled);
    }
    if (!runner.RunsTasksInCurrentSequence()) {
        return ReserveResult::Failure(std::errc::operation_not_permitted);
    }

    const std::lock_guard lock(state->mutex_);
    if (state->closed_after_) {
        return ReserveResult::Failure(std::errc::operation_canceled);
    }
    if (state->pending_ == state->capacity_) {
        return ReserveResult::Failure(std::errc::no_buffer_space);
    }
    if (!state->CanIssueSequence() ||
        state->last_reservation_ == std::numeric_limits<std::uint64_t>::max()) {
        return ReserveResult::Failure(std::errc::value_too_large);
    }

    // Reserve nodes before transferring the callback, leaving the task untouched on failure.
    const TaskQueueState::Key                        key{{}, state->last_reservation_ + 1};
    decltype(TaskSequenceState::pending_)::node_type sequenceKey;
    if (runner.sequence_) {
        decltype(TaskSequenceState::pending_) source;
        sequenceKey = source.extract(source.emplace(key).first);
        state->reserved_sequenced_tasks_.try_emplace(key, std::move(task), runner.sequence_);
    } else {
        state->reserved_tasks_.try_emplace(
            key, std::move(task), TaskShutdownBehavior::BLOCK_SHUTDOWN);
    }
    state->last_reservation_ = key.second;
    ++state->pending_;
    return ReserveResult::Success(TaskReservation(state, key.second, std::move(sequenceKey)));
}

/**
 * @brief Take the pending sequence key and retain the receiving queue weakly.
 * @param state Queue holding the unpublished callback.
 * @param id Unique reservation key.
 * @param sequenceKey Detached key node for a pooled sequence.
 */
TaskReservation::TaskReservation(
    const std::shared_ptr<TaskQueueState>&           state,
    std::uint64_t                                    id,
    decltype(TaskSequenceState::pending_)::node_type sequenceKey) noexcept
    : state_(state), id_(id), sequence_key_(std::move(sequenceKey)) {
}

/**
 * @brief Move the right to publish or discard the reservation.
 * @param other Reservation to disarm.
 */
TaskReservation::TaskReservation(TaskReservation&& other) noexcept
    : state_(std::move(other.state_)),
      id_(std::exchange(other.id_, 0)),
      sequence_key_(std::move(other.sequence_key_)) {
}

/**
 * @brief Release queue capacity before destroying a discarded callback.
 */
TaskReservation::~TaskReservation() {
    if (id_ == 0) {
        return;
    }
    const auto state = state_.lock();
    if (!state) {
        return;
    }

    TaskQueueBucket::PlainTasks::node_type     plain;
    TaskQueueBucket::SequencedTasks::node_type sequenced;
    {
        const std::lock_guard     lock(state->mutex_);
        const TaskQueueState::Key key{{}, id_};
        if (sequence_key_) {
            sequenced = state->reserved_sequenced_tasks_.extract(key);
        } else {
            plain = state->reserved_tasks_.extract(key);
        }
        if (plain || sequenced) {
            --state->pending_;
        }
    }
    // Release user captures after the queue lock is released.
}

/**
 * @brief Observe whether a reserved callback can still be published.
 * @return True before publication, cancellation or queue shutdown.
 */
bool TaskReservation::IsPending() const noexcept {
    if (id_ == 0) {
        return false;
    }
    const auto state = state_.lock();
    if (!state) {
        return false;
    }
    const std::lock_guard lock(state->mutex_);
    return !state->closed_after_;
}

/**
 * @brief Convert the reserved node to a scheduled task in publication order.
 * @return Ticket for a newly published task or an empty ticket after shutdown.
 */
TaskTicket TaskReservation::Publish() noexcept {
    const auto id    = std::exchange(id_, 0);
    const auto state = state_.lock();
    if (id == 0 || !state) {
        return {};
    }

    TaskQueueState::Key key;
    std::uint8_t        bucketIndex = TaskQueueState::BucketFor({});
    {
        const std::lock_guard lock(state->mutex_);
        if (state->closed_after_) {
            return {};
        }

        // Each reservation protects an insertion ID, but receives its actual ID at publication.
        key = {state->NowLocked(), ++state->last_sequence_};
        const TaskQueueState::Key reservedKey{{}, id};
        if (sequence_key_) {
            auto  node            = state->reserved_sequenced_tasks_.extract(reservedKey);
            auto& sequence        = *node.mapped().second;
            bucketIndex           = TaskQueueState::BucketFor(sequence.traits_);
            node.key()            = key;
            sequence_key_.value() = key;
            sequence.pending_.insert(std::move(sequence_key_));
            state->buckets_[bucketIndex].sequenced_tasks_.insert(std::move(node));
            state->RefreshSequence(sequence);
        } else {
            auto node  = state->reserved_tasks_.extract(reservedKey);
            node.key() = key;
            state->buckets_[bucketIndex].tasks_.insert(std::move(node));
        }
        state->WakeNativeLocked();
    }
    state->ready_.notify_one();
    return TaskTicket(state, key.first, key.second, bucketIndex);
}

}  // namespace XOS::Common::Detail
