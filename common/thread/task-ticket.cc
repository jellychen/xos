/**
 * @file task-ticket.cc
 * @brief Linearizes task cancellation against claims from a shared task queue.
 */

#include "task-ticket.h"
#include "task-dispatch.h"
#include "task-queue-state.h"

namespace XOS::Common {

/**
 * @brief Store the weak state and assigned task key.
 * @param state Owning queue state.
 * @param due Task deadline.
 * @param sequence Queue-assigned identifier.
 * @param bucket Task index for its priority and shutdown class.
 */
TaskTicket::TaskTicket(
    const std::shared_ptr<Detail::TaskQueueState>& state,
    Deadline::TimePoint                            due,
    std::uint64_t                                  sequence,
    std::uint8_t                                   bucket) noexcept
    : state_(state), due_(due), sequence_(sequence), bucket_(bucket) {
}

/**
 * @brief Determine whether a successful post issued the ticket.
 * @return True if the ticket has an assigned identifier.
 */
TaskTicket::operator bool() const noexcept {
    return sequence_ != 0;
}

/**
 * @brief Check queue membership and the current shutdown policy.
 * @return True while the callback is available to be taken or canceled.
 */
bool TaskTicket::IsPending() const noexcept {
    const auto state = state_.lock();
    if (!state) {
        return false;
    }
    const std::lock_guard             lock(state->mutex_);
    const Detail::TaskQueueState::Key key{due_, sequence_};
    const auto&                       bucket = state->buckets_[bucket_];
    return state->CanDispatch(bucket_, due_) &&
           (bucket.tasks_.contains(key) || bucket.sequenced_tasks_.contains(key));
}

/**
 * @brief Extract a pending callback before a consumer can take it.
 * @return True when this call removed the callback.
 */
bool TaskTicket::Cancel() const noexcept {
    const auto state = state_.lock();
    if (!state) {
        return false;
    }

    // Detached work keeps the callback alive until the lock is released and waiters can wake.
    Detail::TaskDispatch canceled;
    bool                 reschedule;
    bool                 checkShutdown;
    {
        const std::lock_guard lock(state->mutex_);
        if (!state->CanDispatch(bucket_, due_)) {
            return false;
        }
        const auto previous = state->NextDispatchable();
        canceled            = state->Remove({
            bucket_, {due_, sequence_}
        });
        reschedule          = previous != state->NextDispatchable();
        checkShutdown       = state->closed_after_.has_value() && static_cast<bool>(canceled);
        if (reschedule) {
            state->WakeNativeLocked();
        }
    }
    if (reschedule || checkShutdown) {
        state->ready_.notify_all();
    }
    if (checkShutdown) {
        state->shutdown_progress_.notify_all();
    }
    return static_cast<bool>(canceled);
}

}  // namespace XOS::Common
