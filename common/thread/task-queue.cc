/**
 * @file task-queue.cc
 * @brief Implements bounded task handoff, cancellation and drain-on-close behavior.
 */

#include "task-queue.h"
#include "task-dispatch.h"
#include "task-queue-state.h"
#include "task-sequence-state.h"
#include "task-worker-context.h"
#include "../diagnostics/check.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Limit how many ready task turns can defer a due native timer.
 */
constexpr unsigned kMaxNativeTimerDeferrals = 32;

/**
 * @brief Validate a queue's limit and allocate its shared state.
 * @param capacity Maximum pending task count.
 * @param initialTime Optional initial value for a virtual clock.
 * @return Owned shared queue state.
 * @throws std::invalid_argument If the capacity is zero.
 * @throws std::bad_alloc If the allocation fails.
 */
std::shared_ptr<Detail::TaskQueueState> CreateState(
    std::size_t                         capacity,
    std::optional<TaskQueue::TimePoint> initialTime) {
    if (capacity == 0) {
        throw std::invalid_argument("TaskQueue capacity must be positive");
    }
    return std::make_shared<Detail::TaskQueueState>(capacity, initialTime);
}

}  // namespace

/**
 * @brief Create state that can stay alive briefly during a concurrent ticket cancellation.
 * @param capacity Maximum number of pending tasks.
 * @throws std::invalid_argument If the capacity is zero.
 * @throws std::bad_alloc If the state cannot be allocated.
 */
TaskQueue::TaskQueue(std::size_t capacity) : TaskQueue(capacity, std::nullopt) {
}

/**
 * @brief Create shared queue state in the requested scheduling time domain.
 * @param capacity Maximum number of pending tasks.
 * @param initialTime Virtual time at construction, or empty for the system steady clock.
 * @throws std::invalid_argument If the capacity is zero.
 * @throws std::bad_alloc If the state cannot be allocated.
 */
TaskQueue::TaskQueue(std::size_t capacity, std::optional<TimePoint> initialTime)
    : state_(CreateState(capacity, initialTime)) {
}

/**
 * @brief Detach any remaining callbacks before the owner releases its shared state.
 */
TaskQueue::~TaskQueue() {
    CloseAndDiscard();
}

/**
 * @brief Serialize native wake installation and teardown with all queue notifications.
 * @param context Borrowed adapter state valid until the binding is cleared.
 * @param wake Nonblocking native signal operation, or null when unbinding.
 */
void TaskQueue::SetNativeWake(void* context, void (*wake)(void*) noexcept) noexcept {
    const std::lock_guard lock(state_->mutex_);
    state_->native_context_ = context;
    state_->native_wake_    = wake;
}

/**
 * @brief Submit a task eligible immediately on this queue's clock.
 * @param task Callback to transfer on acceptance.
 * @return True when queued.
 * @throws std::bad_alloc If node allocation fails.
 */
bool TaskQueue::TryPost(Task&& task) {
    return TryPostDelayed(std::move(task), Deadline::Duration::zero());
}

/**
 * @brief Store the task in deadline order without issuing a ticket.
 * @param task Callback to transfer on acceptance.
 * @param due Earliest execution time.
 * @return True when queued.
 * @throws std::bad_alloc If node allocation fails.
 */
bool TaskQueue::TryPostAt(Task&& task, TimePoint due) {
    return static_cast<bool>(PostAt(state_, std::move(task), due));
}

/**
 * @brief Calculate a relative deadline at acceptance and store the task.
 * @param task Callback transferred only on success.
 * @param delay Nonpositive values are immediately eligible.
 * @return True if the queue accepted the callback.
 * @throws std::bad_alloc If node allocation fails.
 */
bool TaskQueue::TryPostDelayed(Task&& task, Deadline::Duration delay) {
    return static_cast<bool>(PostAt(state_, std::move(task), std::nullopt, {}, {}, delay));
}

/**
 * @brief Issue a ticket for an immediately eligible task.
 * @param task Callback to transfer on acceptance.
 * @return Ticket or an empty value when rejected.
 * @throws std::bad_alloc If node allocation fails.
 */
TaskTicket TaskQueue::TryPostCancelable(Task&& task) {
    return TryPostCancelableDelayed(std::move(task), Deadline::Duration::zero());
}

/**
 * @brief Issue a ticket containing a weak queue reference and the scheduled task key.
 * @param task Callback to transfer on acceptance.
 * @param due Earliest execution time.
 * @return Ticket or an empty value when rejected.
 * @throws std::bad_alloc If node allocation fails.
 */
TaskTicket TaskQueue::TryPostCancelableAt(Task&& task, TimePoint due) {
    return PostCancelable(std::move(task), due, Deadline::Duration::zero());
}

/**
 * @brief Post relative to the queue's clock and issue a cancellation ticket.
 * @param task Callback transferred on acceptance.
 * @param delay Nonpositive values are immediately eligible.
 * @return Ticket for accepted work or an empty ticket.
 * @throws std::bad_alloc If node allocation fails.
 */
TaskTicket TaskQueue::TryPostCancelableDelayed(Task&& task, Deadline::Duration delay) {
    return PostCancelable(std::move(task), std::nullopt, delay);
}

/**
 * @brief Commit a callback and construct a ticket from its assigned key.
 * @param task Callback transferred only on success.
 * @param due Absolute deadline, or empty to use the relative delay.
 * @param delay Delay measured from acceptance when due is empty.
 * @return Ticket or an empty value on rejection.
 * @throws std::bad_alloc If node allocation fails.
 */
TaskTicket
TaskQueue::PostCancelable(Task&& task, std::optional<TimePoint> due, Deadline::Duration delay) {
    const auto result = PostAt(state_, std::move(task), due, {}, {}, delay);
    if (!result) {
        return {};
    }
    const auto& [deadline, id] = result.GetValue();
    return TaskTicket(state_, deadline, id, Detail::TaskQueueState::BucketFor({}));
}

/**
 * @brief Publish a new timer deadline, reusing its existing node if it is still pending.
 * @param state Queue retained by the scheduling caller.
 * @param delay Time from acceptance to eligibility.
 * @param repeating True to rule out a periodic deadline at the current instant.
 * @param replacement New callback, or null to reset the existing callback.
 * @param ticket Timer ticket replaced atomically with its entry.
 * @param retired Receives the old callback without destroying captures under the queue lock.
 * @return Empty status on success or a scheduling error.
 * @throws std::bad_alloc If first-time insertion fails.
 */
std::errc TaskQueue::ArmTimer(
    const std::shared_ptr<Detail::TaskQueueState>& state,
    Deadline::Duration                             delay,
    bool                                           repeating,
    Task*                                          replacement,
    TaskTicket&                                    ticket,
    Task&                                          retired) {
    constexpr auto kBucket = Detail::TaskQueueState::BucketFor({});
    {
        const std::lock_guard lock(state->mutex_);
        if (state->closed_after_) {
            return std::errc::operation_canceled;
        }
        auto&      tasks   = state->buckets_[kBucket].tasks_;
        const auto current = tasks.find({ticket.due_, ticket.sequence_});
        if (current == tasks.end()) {
            if (!replacement) {
                return std::errc::operation_canceled;
            }
            if (state->pending_ == state->capacity_) {
                return std::errc::no_buffer_space;
            }
        }
        if (!state->CanIssueSequence()) {
            return std::errc::value_too_large;
        }

        const auto now = state->NowLocked();
        const auto due = Deadline::After(delay, now).GetTimePoint();
        if (repeating && due == now) {
            // Saturation must not leave a periodic timer permanently ready at the final tick.
            return std::errc::value_too_large;
        }
        const Key key{due, state->last_sequence_ + 1};
        if (current != tasks.end()) {
            auto node  = tasks.extract(current);
            node.key() = key;
            if (replacement) {
                retired             = std::move(node.mapped().first);
                node.mapped().first = std::move(*replacement);
            }
            tasks.insert(std::move(node));
        } else {
            tasks.try_emplace(key, std::move(*replacement), TaskShutdownBehavior::BLOCK_SHUTDOWN);
            ++state->pending_;
        }
        state->last_sequence_ = key.second;
        ticket                = TaskTicket(state, due, key.second, kBucket);
        state->WakeNativeLocked();
    }
    state->ready_.notify_one();
    return {};
}

/**
 * @brief Commit a task and its sequence membership before waking waiters.
 * @param state Queue state retained by the posting thread.
 * @param task Callback transferred after all required allocations succeed.
 * @param due Absolute execution time, or empty to apply a delay from acceptance.
 * @param traits Valid scheduling traits for the receiving indexes.
 * @param sequence Logical sequence for serial execution, or empty for plain work.
 * @param delay Relative delay when no absolute deadline was supplied.
 * @return Ordered key for an accepted task or the reason for rejection.
 * @throws std::bad_alloc If task or sequence indexing storage cannot be allocated.
 */
Result<TaskQueue::Key, std::errc> TaskQueue::PostAt(
    const std::shared_ptr<Detail::TaskQueueState>&    state,
    Task&&                                            task,
    std::optional<TimePoint>                          due,
    TaskTraits                                        traits,
    const std::shared_ptr<Detail::TaskSequenceState>& sequence,
    Deadline::Duration                                delay) {
    using PostResult = Result<Key, std::errc>;
    Key  key;
    bool wakeWorker = true;
    {
        const std::lock_guard lock(state->mutex_);
        if (!task) {
            return PostResult::Failure(std::errc::invalid_argument);
        }
        if (state->closed_after_) {
            return PostResult::Failure(std::errc::operation_canceled);
        }
        if (state->pending_ == state->capacity_) {
            return PostResult::Failure(std::errc::no_buffer_space);
        }
        if (!state->CanIssueSequence()) {
            return PostResult::Failure(std::errc::value_too_large);
        }

        // Relative posts sample the clock at acceptance, atomically with virtual advances.
        const auto deadline =
            due ? *due : Deadline::After(delay, state->NowLocked()).GetTimePoint();
        key          = {deadline, state->last_sequence_ + 1};
        auto& bucket = state->buckets_[Detail::TaskQueueState::BucketFor(traits)];
        if (sequence) {
            auto entry = bucket.sequenced_tasks_.try_emplace(key).first;
            try {
                sequence->pending_.insert(key);
            } catch (...) {
                // The callback is still owned by the caller until both indexes succeed.
                bucket.sequenced_tasks_.erase(entry);
                throw;
            }
            entry->second = {std::move(task), sequence};
            state->RefreshSequence(*sequence);
            // Work behind an existing head or running callback cannot be claimed yet.
            wakeWorker = sequence->ready_position_ && (*sequence->ready_position_)->first == key;
        } else {
            bucket.tasks_.try_emplace(key, std::move(task), traits.shutdown_behavior_);
        }
        state->last_sequence_ = key.second;
        ++state->pending_;
        if (wakeWorker) {
            state->WakeNativeLocked();
        }
    }
    if (wakeWorker) {
        state->ready_.notify_one();
    }
    return PostResult::Success(key);
}

/**
 * @brief Lock and take one ready task if available.
 * @return Task or an empty callback when no eligible work is ready.
 */
TaskQueue::Task TaskQueue::TryTake() {
    const std::lock_guard lock(state_->mutex_);
    return TakeLocked(false).callback_;
}

/**
 * @brief Claim a native timer deadline without holding the queue lock during its callbacks.
 * @return True if the owner dispatched the timer source.
 */
bool TaskQueue::TryDispatchNativeTimer() {
    Detail::TaskDispatch work;
    {
        const std::lock_guard lock(state_->mutex_);
        work = TakeNativeTimerLocked();
    }
    if (!work) {
        return false;
    }
    work.timer_dispatch_(work.timer_context_);
    return true;
}

/**
 * @brief Claim a due timer after honoring a bounded number of earlier task turns.
 * @return Borrowed dispatch or empty work when a timer is not due or has deferred.
 */
Detail::TaskDispatch TaskQueue::TakeNativeTimerLocked() noexcept {
    const auto& due = state_->native_timer_due_;
    if (!due) {
        return {};
    }
    if (*due > state_->NowLocked()) {
        state_->native_timer_deferrals_ = 0;
        return {};
    }
    if (state_->native_timer_deferrals_ < kMaxNativeTimerDeferrals) {
        const auto next = state_->NextDispatchable();
        if (next && next->first <= *due) {
            // Producers can keep submitting tasks with past deadlines while the timer is due.
            ++state_->native_timer_deferrals_;
            return {};
        }
    }
    state_->native_timer_deferrals_ = 0;
    state_->native_timer_due_.reset();
    return {
        .timer_context_  = state_->native_timer_context_,
        .timer_dispatch_ = state_->native_timer_dispatch_,
    };
}

/**
 * @brief Wait until a ready task is available or no more tasks will run.
 * @return Task or an empty callback on shutdown.
 */
TaskQueue::Task TaskQueue::WaitTake() {
    for (;;) {
        auto work = WaitTakeImpl(false);
        if (!work.timer_dispatch_) {
            return std::move(work.callback_);
        }
        work.timer_dispatch_(work.timer_context_);
    }
}

/**
 * @brief Wait for work that the consumer may claim.
 * @param trackWorker True if the consumer reports completion back to this queue.
 * @return Owned dispatch including any sequence held through execution.
 */
Detail::TaskDispatch TaskQueue::WaitTakeImpl(bool trackWorker) {
    std::unique_lock lock(state_->mutex_);
    const bool       compensated = trackWorker && state_->max_compensation_ != 0;
    for (;;) {
        std::optional<TimePoint> nextIncrease;
        const bool               canTake = !compensated || state_->CanStartWorkerTask(nextIncrease);
        if (canTake) {
            if (!trackWorker) {
                if (auto timer = TakeNativeTimerLocked()) {
                    return timer;
                }
            }
            if (auto work = TakeLocked(trackWorker)) {
                return work;
            }
        }
        if (state_->closed_after_ && (!compensated || !state_->HasDrainableTasks())) {
            // A compensated worker stays available if ready work still needs a slot.
            return {};
        }

        const auto next = state_->NextDispatchable();
        if (const auto timerDue = state_->native_timer_due_; !trackWorker && timerDue &&
                                                             (!next || *timerDue < next->first) &&
                                                             *timerDue != TimePoint::max()) {
            // The task loop waits until it is notified or the next timer is due.
            state_->ready_.wait_until(lock, *timerDue);
            continue;
        }
        if (next && state_->virtual_now_) {
            // In a virtual owner loop, work can become ready as soon as the queue is idle.
            *state_->virtual_now_ = next->first;
            continue;
        }
        if (next && (canTake || nextIncrease)) {
            // Work can run only when its own deadline and a worker slot are both available.
            const auto wake = canTake ? next->first : std::max(next->first, *nextIncrease);
            if (wake != TimePoint::max()) {
                state_->ready_.wait_until(lock, wake);
                continue;
            }
        }
        state_->ready_.wait(lock);
    }
}

/**
 * @brief Configure execution limits before workers can observe the queue.
 * @param baseWorkers Normal number of concurrent tasks.
 * @param maxCompensation Upper bound on additional compensated dispatches.
 * @param mayBlockThreshold Delay before a MAY_BLOCK scope enables compensation.
 */
void TaskQueue::ConfigureWorkers(
    std::size_t        baseWorkers,
    std::size_t        maxCompensation,
    Deadline::Duration mayBlockThreshold) noexcept {
    state_->base_worker_limit_   = baseWorkers;
    state_->max_compensation_    = maxCompensation;
    state_->may_block_threshold_ = mayBlockThreshold;
}

/**
 * @brief Inspect the immutable compensation limit of this group.
 * @return True when this group admits extra workers for blocking scopes.
 */
bool TaskQueue::SupportsBlockingCompensation() const noexcept {
    return state_->max_compensation_ != 0;
}

/**
 * @brief Track the outer scope and make a nested WILL_BLOCK immediately effective.
 * @param worker Worker declaring a blocking scope.
 * @param willBlock True to skip the MAY_BLOCK grace period.
 * @return Number of supplemental OS threads that could be needed.
 */
std::size_t TaskQueue::EnterBlocking(Detail::TaskWorkerContext& worker, bool willBlock) noexcept {
    std::size_t wanted;
    {
        const std::lock_guard lock(state_->mutex_);
        if (worker.blocking_depth_++ == 0) {
            const auto now = Deadline::Clock::now();
            worker.compensation_at_ =
                willBlock ? now : Deadline::After(state_->may_block_threshold_, now).GetTimePoint();
            worker.next_blocker_ = state_->blockers_;
            state_->blockers_    = &worker;
            ++state_->blocking_workers_;
        } else if (willBlock) {
            const auto now = Deadline::Clock::now();
            if (worker.compensation_at_ <= now) {
                return 0;
            }
            worker.compensation_at_ = now;
        } else {
            return 0;
        }
        wanted = std::min(state_->max_compensation_, state_->blocking_workers_);
    }
    state_->ready_.notify_all();
    return wanted;
}

/**
 * @brief Unlink the worker after its outermost scope exits without revoking active dispatches.
 * @param worker Worker whose scope ended.
 */
void TaskQueue::LeaveBlocking(Detail::TaskWorkerContext& worker) noexcept {
    const std::lock_guard lock(state_->mutex_);
    CHECK(worker.blocking_depth_ != 0);
    if (--worker.blocking_depth_ != 0) {
        return;
    }
    auto** position = &state_->blockers_;
    while (*position != &worker) {
        CHECK(*position);
        position = &(*position)->next_blocker_;
    }
    *position = std::exchange(worker.next_blocker_, nullptr);
    --state_->blocking_workers_;
}

/**
 * @brief Read the time domain used by posts, dispatch and shutdown.
 * @return Current virtual or steady-clock time.
 */
TaskQueue::TimePoint TaskQueue::NowTicks() const noexcept {
    const std::lock_guard lock(state_->mutex_);
    return state_->NowLocked();
}

/**
 * @brief Advance the virtual clock under the lock used to accept and cancel tasks.
 * @param delay Nonnegative duration to add with saturation.
 */
void TaskQueue::AdvanceVirtualClock(Deadline::Duration delay) noexcept {
    const std::lock_guard lock(state_->mutex_);
    auto&                 now = *state_->virtual_now_;
    now                       = Deadline::After(delay, now).GetTimePoint();
}

/**
 * @brief Claim the next virtual-time task without waiting or advancing past the limit.
 * @param limit Latest eligible deadline.
 * @param advanceToLimit True to reach the limit when the queue has no eligible work.
 * @param canTake True when the caller can execute one more task.
 * @return Owned task, empty success, or resource_unavailable_try_again.
 */
Result<TaskQueue::Task, std::errc>
TaskQueue::TakeVirtualUntil(TimePoint limit, bool advanceToLimit, bool canTake) {
    using TakeResult = Result<Task, std::errc>;
    const std::lock_guard lock(state_->mutex_);
    const auto            next = state_->NextDispatchable();
    auto&                 now  = *state_->virtual_now_;
    if (!next || next->first > limit) {
        if (advanceToLimit && now < limit) {
            now = limit;
        }
        return TakeResult::Success(Task{});
    }
    if (!canTake) {
        return TakeResult::Failure(std::errc::resource_unavailable_try_again);
    }
    if (now < next->first) {
        now = next->first;
    }
    return TakeResult::Success(TakeLocked(false).callback_);
}

/**
 * @brief Observe the next eligible timer target for an external pump.
 * @return Earliest deadline or no target.
 */
std::optional<TaskQueue::TimePoint> TaskQueue::NextDeadline() const noexcept {
    const std::lock_guard lock(state_->mutex_);
    return state_->NextDeadlineLocked();
}

/**
 * @brief Stop accepting work and leave currently ready tasks to drain.
 */
void TaskQueue::Close() {
    CloseState(state_, false);
}

/**
 * @brief Stop accepting work and cancel all tasks that have not been claimed.
 */
void TaskQueue::CloseAndDiscard() {
    CloseState(state_, true);
}

/**
 * @brief Publish a close policy before destroying callbacks outside the lock.
 * @param state Queue retained until canceled captures have been released.
 * @param discardReady True to discard ready tasks as well as future work.
 */
void TaskQueue::CloseState(std::shared_ptr<Detail::TaskQueueState> state, bool discardReady) {
    {
        const std::lock_guard lock(state->mutex_);
        if (state->closed_after_ && (!discardReady || state->discard_ready_)) {
            return;
        }
        if (!state->closed_after_) {
            state->closed_after_ = state->NowLocked();
        }
        state->discard_ready_ = discardReady;
        state->native_timer_due_.reset();
        state->native_timer_deferrals_ = 0;
        state->WakeNativeLocked();
    }
    state->ready_.notify_all();
    if (discardReady) {
        state->shutdown_progress_.notify_all();
    }
    DiscardClosedTasks(state);
}

/**
 * @brief Stop both worker groups before canceled captures can call back into the runner.
 * @param other Distinct queue owned by the same runner.
 */
void TaskQueue::CloseTogether(TaskQueue& other) {
    const auto first  = state_;
    const auto second = other.state_;
    {
        const std::scoped_lock lock(first->mutex_, second->mutex_);
        if (first->closed_after_) {
            // Paired shutdown is published once, at the same cutoff for both queues.
            return;
        }
        const auto cutoff     = Deadline::Clock::now();
        first->closed_after_  = cutoff;
        second->closed_after_ = cutoff;
    }
    first->ready_.notify_all();
    second->ready_.notify_all();
    DiscardClosedTasks(first);
    DiscardClosedTasks(second);
}

/**
 * @brief Release pending callbacks that cannot run under the current close policy.
 * @param state Closed queue retained by the caller.
 */
void TaskQueue::DiscardClosedTasks(const std::shared_ptr<Detail::TaskQueueState>& state) {
    std::unique_lock lock(state->mutex_);
    // Detach one callback at a time so shutdown requires no storage allocation. Capture
    // destructors may call back into the queue or strengthen the policy before the next iteration.
    const auto discardReserved = [&](auto& reservations) {
        while (!reservations.empty()) {
            {
                auto canceled = reservations.extract(reservations.begin());
                --state->pending_;
                lock.unlock();
            }
            lock.lock();
        }
    };
    discardReserved(state->reserved_tasks_);
    discardReserved(state->reserved_sequenced_tasks_);
    while (const auto next = state->NextDiscarded()) {
        {
            auto canceled = state->Remove(*next);
            lock.unlock();
        }
        lock.lock();
    }
}

/**
 * @brief Claim a ready task and make any associated sequence temporarily busy.
 * @param trackWorker True to account for a blocking worker claim during shutdown.
 * @return Owned dispatch or an empty value when a task is not ready.
 */
Detail::TaskDispatch TaskQueue::TakeLocked(bool trackWorker) noexcept {
    if (state_->pending_ == 0) {
        return {};
    }
    const auto selected = state_->SelectReady(state_->NowLocked());
    if (!selected) {
        return {};
    }
    const auto& [bucketIndex, key] = *selected;
    const auto& readySequences     = state_->buckets_[bucketIndex].ready_sequences_;
    const auto  nextSequence       = readySequences.begin();
    if (nextSequence != readySequences.end() && nextSequence->first == key) {
        nextSequence->second->running_ = true;
    }
    auto work = state_->Remove(*selected);
    if (trackWorker) {
        if (state_->max_compensation_ != 0) {
            ++state_->active_workers_;
        }
        if (work.shutdown_behavior_ != TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN) {
            ++state_->shutdown_blocking_active_;
        }
    }
    return work;
}

/**
 * @brief Publish execution completion after the work and its captures have been destroyed.
 * @param work Dispatch whose active accounting and sequence claim are being released.
 */
void TaskQueue::FinishTask(const Detail::TaskDispatch& work) noexcept {
    const bool blocksShutdown =
        work.shutdown_behavior_ != TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN;
    const bool compensated = state_->max_compensation_ != 0;
    if (!blocksShutdown && !work.sequence_ && !compensated) {
        return;
    }
    bool becameEligible    = false;
    bool checkShutdown     = false;
    bool wakeClosedWorkers = false;
    {
        const std::lock_guard lock(state_->mutex_);
        if (work.sequence_) {
            auto& sequence    = *work.sequence_;
            sequence.running_ = false;
            state_->RefreshSequence(sequence);
            becameEligible = sequence.ready_position_.has_value();
        }
        if (blocksShutdown) {
            --state_->shutdown_blocking_active_;
            checkShutdown = state_->closed_after_ && state_->shutdown_blocking_active_ == 0;
        }
        if (compensated) {
            --state_->active_workers_;
            wakeClosedWorkers = state_->closed_after_.has_value();
        }
    }
    if (wakeClosedWorkers) {
        state_->ready_.notify_all();
    } else if (becameEligible || compensated) {
        state_->ready_.notify_one();
    }
    if (checkShutdown) {
        state_->shutdown_progress_.notify_all();
    }
}

/**
 * @brief Wait until eligible callbacks and active shutdown blockers finish.
 */
void TaskQueue::WaitForShutdown() {
    std::unique_lock lock(state_->mutex_);
    state_->shutdown_progress_.wait(lock, [this] { return !state_->HasShutdownWork(); });
}

}  // namespace XOS::Common
