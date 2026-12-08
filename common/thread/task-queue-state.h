/**
 * @file task-queue-state.h
 * @brief Defines shared state used by a task queue and its weak cancellation tickets.
 */

#ifndef COMMON_THREAD_TASK_QUEUE_STATE_H
#define COMMON_THREAD_TASK_QUEUE_STATE_H

#include "task-queue-bucket.h"

#include <array>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <optional>

namespace XOS::Common::Detail {

struct TaskDispatch;
struct TaskSequenceState;
struct TaskWorkerContext;

/**
 * @brief Queue state retained briefly by a cancellation operation even after owner teardown.
 */
struct TaskQueueState {
    /**
     * @brief Ordering key consisting of a deadline and its unique insertion sequence.
     */
    using Key = TaskQueueBucket::Key;

    /**
     * @brief Idle sequences indexed by the deadline and ID of their first pending task.
     * @details Each indexed sequence is retained by the corresponding task in sequenced_tasks_.
     */
    using ReadySequences = TaskQueueBucket::ReadySequences;

    /**
     * @brief Bucket index and ordered key identifying a pending callback.
     */
    using Address = std::pair<std::uint8_t, Key>;

    /**
     * @brief Construct empty storage with a fixed task count limit.
     * @param capacity Positive maximum number of pending tasks.
     * @param initialTime Starting value for a virtual queue, or empty to use the steady clock.
     */
    TaskQueueState(std::size_t capacity, std::optional<TaskQueue::TimePoint> initialTime)
        : capacity_(capacity), virtual_now_(initialTime) {
    }

    /**
     * @brief Sample the time domain that governs scheduling and shutdown.
     * @return Virtual time when installed, otherwise a steady-clock sample.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] TaskQueue::TimePoint NowLocked() const noexcept {
        return virtual_now_ ? *virtual_now_ : Deadline::Clock::now();
    }

    /**
     * @brief Select an index from the traits that control pending dispatch.
     * @param traits Valid scheduling traits for the target queue.
     * @return Index keyed by priority and eligibility after closure.
     */
    [[nodiscard]] static constexpr std::uint8_t BucketFor(TaskTraits traits) noexcept {
        const auto priority = static_cast<std::size_t>(traits.priority_);
        const auto offset   = traits.shutdown_behavior_ == TaskShutdownBehavior::BLOCK_SHUTDOWN
                                  ? 0
                                  : dispatch_weights_.size();
        return static_cast<std::uint8_t>(priority + offset);
    }

    /**
     * @brief Validate incoming priority and shutdown policy before indexing.
     * @param traits Scheduling values supplied by the caller.
     * @return True if both enum values are supported.
     */
    [[nodiscard]] static constexpr bool IsValid(TaskTraits traits) noexcept {
        return static_cast<std::size_t>(traits.priority_) < dispatch_weights_.size() &&
               traits.shutdown_behavior_ <= TaskShutdownBehavior::BLOCK_SHUTDOWN;
    }

    /**
     * @brief Check whether an indexed task is still permitted to run after shutdown.
     * @param bucket Index obtained from BucketFor().
     * @param due Deadline to check.
     * @return True if the task has not been excluded by the close policy.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] bool CanDispatch(std::size_t bucket, TaskQueue::TimePoint due) const noexcept {
        return !discard_ready_ &&
               (!closed_after_ || (bucket < dispatch_weights_.size() && due <= *closed_after_));
    }

    /**
     * @brief Check whether new work can obtain an ID without consuming a reserved task's ID.
     * @return True when an unreserved insertion identifier is available.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] bool CanIssueSequence() const noexcept {
        return std::numeric_limits<std::uint64_t>::max() - last_sequence_ >
               reserved_tasks_.size() + reserved_sequenced_tasks_.size();
    }

    /**
     * @brief Find the earliest task that dispatch may claim, including delayed work.
     * @return Task key or an empty value when all tasks are blocked or discarded.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] std::optional<Key> NextDispatchable() const noexcept;

    /**
     * @brief Include the native timer when computing the next task wakeup.
     * @return Earliest eligible task or timer deadline, or an empty value.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] std::optional<TaskQueue::TimePoint> NextDeadlineLocked() const noexcept {
        const auto next = NextDispatchable();
        if (native_timer_due_ && (!next || *native_timer_due_ < next->first)) {
            return native_timer_due_;
        }
        return next ? std::optional(next->first) : std::nullopt;
    }

    /**
     * @brief Select ready work under the weighted dispatch policy.
     * @param now Steady-clock time used to test readiness.
     * @return Address of a ready task, or an empty value.
     * @pre The caller holds mutex_ and claims the selected task before releasing it.
     */
    [[nodiscard]] std::optional<Address> SelectReady(TaskQueue::TimePoint now) noexcept;

    /**
     * @brief Select discarded work for cleanup outside the queue lock.
     * @return First excluded work when discarding all, otherwise last excluded work.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] std::optional<Address> NextDiscarded() const noexcept;

    /**
     * @brief Determine whether shutdown still owes dispatch or completion.
     * @return True when a ready task remains to drain or a blocking callback is active.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] bool HasShutdownWork() const noexcept;

    /**
     * @brief Check for any pending work that must drain after closure, including busy sequences.
     * @return True while the queue still owes dispatch.
     * @pre The caller holds mutex_ and has published closure.
     */
    [[nodiscard]] bool HasDrainableTasks() const noexcept;

    /**
     * @brief Check available worker capacity, accounting for active blocking scopes.
     * @param nextIncrease Receives the next possible threshold when capacity is unavailable.
     * @return True when a worker may claim another task.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] bool CanStartWorkerTask(
        std::optional<TaskQueue::TimePoint>& nextIncrease) const noexcept;

    /**
     * @brief Detach an indexed callback and refresh its sequence.
     * @param address Bucket and key of the task to remove.
     * @return Removed callback and sequence, or an empty dispatch if already absent.
     * @pre The caller holds mutex_ and releases user captures outside the lock.
     */
    [[nodiscard]] TaskDispatch Remove(const Address& address) noexcept;

    /**
     * @brief Reposition a sequence's reserved node without allocating.
     * @param sequence Idle or running sequence whose first pending task may have changed.
     * @pre The caller holds mutex_ and retains the sequence.
     */
    void RefreshSequence(TaskSequenceState& sequence) noexcept;

    /**
     * @brief Interrupt a native pump after a change in dispatch eligibility.
     * @pre The caller holds mutex_, which also protects unbinding the native resources.
     */
    void WakeNativeLocked() const noexcept {
        if (native_wake_) {
            native_wake_(native_context_);
        }
    }

    /**
     * @brief Maximum number of pending callbacks.
     */
    const std::size_t capacity_;

    /**
     * @brief Dispatch credits issued per round in ascending priority order.
     */
    static constexpr std::array<unsigned, 3> dispatch_weights_{1, 4, 8};

    /**
     * @brief Guards queue contents, sequence indexes, and dispatch and shutdown accounting.
     */
    std::mutex mutex_;

    /**
     * @brief Wakes idle workers for changes to work, deadlines, or shutdown state.
     */
    std::condition_variable ready_;

    /**
     * @brief Notifies shutdown waiters when blocking tasks or workers finish.
     */
    std::condition_variable shutdown_progress_;

    /**
     * @brief Priority buckets split into work that may drain on shutdown and work that is removed.
     */
    std::array<TaskQueueBucket, 2 * dispatch_weights_.size()> buckets_;

    /**
     * @brief Remaining dispatch credits for each priority in the current scheduling round.
     */
    std::array<unsigned, dispatch_weights_.size()> credits_ = dispatch_weights_;

    /**
     * @brief Number of claimed tasks whose completion participates in shutdown.
     */
    std::size_t shutdown_blocking_active_ = 0;

    /**
     * @brief Last assigned task order key, used to break ties between deadlines.
     */
    std::uint64_t last_sequence_ = 0;

    /**
     * @brief Monotonic cutoff for graceful draining, unset while admission is open.
     */
    std::optional<TaskQueue::TimePoint> closed_after_;

    /**
     * @brief Manual time for deterministic execution, unset to use the system steady clock.
     */
    std::optional<TaskQueue::TimePoint> virtual_now_;

    /**
     * @brief Whether shutdown also discards callbacks eligible at the cutoff.
     */
    bool discard_ready_ = false;

    /**
     * @brief Borrowed native wake context cleared under the queue mutex before teardown.
     */
    void* native_context_ = nullptr;

    /**
     * @brief Native wake callback invoked with the registered context under the queue mutex.
     */
    void (*native_wake_)(void*) noexcept = nullptr;

    /**
     * @brief Deadline of the owner-thread timer source, which uses no queue slot.
     */
    std::optional<TaskQueue::TimePoint> native_timer_due_;

    /**
     * @brief Borrowed timer source context passed to the owner-thread dispatch callback.
     */
    void* native_timer_context_ = nullptr;

    /**
     * @brief Owner-thread callback for a claimed native timer wake.
     */
    void (*native_timer_dispatch_)(void*) = nullptr;
    /**
     * @brief Consecutive turns yielded by a due timer.
     */
    unsigned native_timer_deferrals_ = 0;

    /**
     * @brief Preallocated unsequenced callbacks awaiting publication.
     */
    TaskQueueBucket::PlainTasks reserved_tasks_;

    /**
     * @brief Preallocated sequenced callbacks awaiting publication.
     */
    TaskQueueBucket::SequencedTasks reserved_sequenced_tasks_;

    /**
     * @brief Number of queued and reserved callbacks counted against capacity.
     */
    std::size_t pending_ = 0;

    /**
     * @brief Last issued unpublished reservation identifier.
     */
    std::uint64_t last_reservation_ = 0;

    /**
     * @brief Configured baseline number of workers for dispatch accounting.
     */
    std::size_t base_worker_limit_ = 0;

    /**
     * @brief Configured ceiling on extra workers for blocked callbacks.
     */
    std::size_t max_compensation_ = 0;

    /**
     * @brief Steady delay before a MAY_BLOCK scope qualifies for compensation.
     */
    Deadline::Duration may_block_threshold_{};

    /**
     * @brief Number of workers currently accounted as active by the queue.
     */
    std::size_t active_workers_ = 0;

    /**
     * @brief Number of active workers enrolled as blocked.
     */
    std::size_t blocking_workers_ = 0;

    /**
     * @brief Head of the intrusive list of workers enrolled for blocking compensation.
     */
    TaskWorkerContext* blockers_ = nullptr;

    /**
     * @brief Locate the earliest dispatchable key at one priority, including delayed work.
     * @param bucket Index storing the requested priority and shutdown class.
     * @return Borrowed key valid with the mutex held until the index is modified.
     */
    [[nodiscard]] const Key* NextInBucket(std::size_t bucket) const noexcept;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_QUEUE_STATE_H
