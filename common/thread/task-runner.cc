/**
 * @file task-runner.cc
 * @brief Implements worker ownership, dispatch and asynchronous shutdown.
 */

#include "task-runner.h"
#include "task-dispatch.h"
#include "task-queue-state.h"
#include "task-sequence-state.h"
#include "task-worker-context.h"
#include "../diagnostics/check.h"
#include "../diagnostics/log.h"
#include "../functional/scope-exit.h"

#include <array>
#include <exception>
#include <new>
#include <stdexcept>
#include <utility>

namespace XOS::Common {
/**
 * @brief Create workers after queue initialization and close the queue on partial startup failure.
 * @param workers Positive thread count.
 * @param capacity Positive pending work limit.
 * @throws std::invalid_argument If either limit is zero.
 * @throws std::system_error If a worker fails to start.
 * @throws std::bad_alloc If initial storage cannot be allocated.
 */
TaskRunner::TaskRunner(std::size_t workers, std::size_t capacity)
    : TaskRunner(TaskRunnerOptions{.workers_ = workers, .capacity_ = capacity}) {
}

/**
 * @brief Initialize both queues and roll back worker creation if either group fails to start.
 * @param options Thread counts and pending capacity per group.
 * @throws std::invalid_argument If group limits or the compensation threshold are invalid.
 * @throws std::length_error If the combined worker count exceeds container limits.
 * @throws std::system_error If a worker cannot start.
 * @throws std::bad_alloc If initial storage cannot be allocated.
 */
TaskRunner::TaskRunner(const TaskRunnerOptions& options) : queue_(options.capacity_) {
    if (options.workers_ == 0) {
        throw std::invalid_argument("TaskRunner requires at least one worker");
    }
    if ((options.blocking_workers_ == 0) != (options.blocking_capacity_ == 0)) {
        throw std::invalid_argument("TaskRunner blocking worker count and capacity must agree");
    }
    if (options.blocking_workers_ == 0 && options.blocking_compensation_workers_ != 0) {
        throw std::invalid_argument("TaskRunner requires a blocking group for its compensation");
    }
    if (options.may_block_threshold_ < Deadline::Duration::zero()) {
        throw std::invalid_argument(
            "TaskRunner blocking compensation threshold must be nonnegative");
    }
    std::size_t maxWorkers = 0;
    for (const auto count : std::array{
             options.workers_,
             options.blocking_workers_,
             options.compensation_workers_,
             options.blocking_compensation_workers_}) {
        if (count > workers_.max_size() - maxWorkers) {
            throw std::length_error("TaskRunner worker count exceeds the container limit");
        }
        maxWorkers += count;
    }
    queue_.ConfigureWorkers(
        options.workers_, options.compensation_workers_, options.may_block_threshold_);
    if (options.blocking_workers_ != 0) {
        blocking_queue_ = std::make_unique<TaskQueue>(options.blocking_capacity_);
        blocking_queue_->ConfigureWorkers(
            options.blocking_workers_,
            options.blocking_compensation_workers_,
            options.may_block_threshold_);
    }
    workers_.reserve(maxWorkers);
    try {
        StartWorkers(queue_, options.workers_);
        if (blocking_queue_) {
            StartWorkers(*blocking_queue_, options.blocking_workers_);
        }
    } catch (...) {
        // Queue closure also wakes workers after a partially successful startup.
        CloseAndJoin();
        throw;
    }
}

/**
 * @brief Add workers for a queue after its storage and the thread vector are initialized.
 * @param queue Queue retained by the runner until after the workers join.
 * @param count Number of workers to start.
 * @throws std::system_error If a worker cannot start.
 */
void TaskRunner::StartWorkers(TaskQueue& queue, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        workers_.emplace_back([this, &queue] { Run(queue); });
    }
}

/**
 * @brief Add as many supplemental workers as the group can presently use.
 * @param queue Group requesting more execution slots.
 * @param wanted Bounded total of supplemental threads requested by the queue.
 */
void TaskRunner::EnsureCompensationWorkers(TaskQueue& queue, std::size_t wanted) noexcept {
    const std::lock_guard lock(workers_mutex_);
    auto& started = &queue == &queue_ ? ordinary_compensation_count_ : blocking_compensation_count_;
    try {
        while (started < wanted) {
            workers_.emplace_back([this, &queue] { Run(queue); });
            ++started;
        }
    } catch (const std::system_error&) {
        // Keep already-started workers and allow a later scope to retry.
    } catch (const std::bad_alloc&) {
        // The OS thread's startup state may require memory even with reserved vector capacity.
    }
}

/**
 * @brief Close work delivery and join the dedicated threads before destruction.
 */
TaskRunner::~TaskRunner() {
    CHECK(!IsRunningOnCurrentThread());
    CloseAndJoin();
}

/**
 * @brief Drain ready tasks and join each worker managed by the runner.
 */
void TaskRunner::CloseAndJoin() {
    Close();
    std::unique_lock lock(workers_mutex_);
    for (std::size_t index = 0; index < workers_.size(); ++index) {
        auto worker = std::move(workers_[index]);
        // An active worker can still annotate blocking work needed for the close drain.
        lock.unlock();
        worker.join();
        lock.lock();
    }
}

/**
 * @brief Hand immediate work to the shared queue.
 * @param task Callback transferred on success.
 * @return True if accepted.
 * @throws std::bad_alloc If task storage cannot be allocated.
 */
bool TaskRunner::TryPost(Task&& task) {
    return queue_.TryPost(std::move(task));
}

/**
 * @brief Hand timed work to the shared queue.
 * @param task Callback transferred on success.
 * @param due Earliest time the task can run.
 * @return True if accepted.
 * @throws std::bad_alloc If task storage cannot be allocated.
 */
bool TaskRunner::TryPostAt(Task&& task, Deadline::TimePoint due) {
    return queue_.TryPostAt(std::move(task), due);
}

/**
 * @brief Post work and let the caller cancel it before a consumer takes the task.
 * @param task Callback transferred on acceptance.
 * @return A ticket or an empty result when rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket TaskRunner::TryPostCancelable(Task&& task) {
    return queue_.TryPostCancelable(std::move(task));
}

/**
 * @brief Schedule work and let the caller cancel it while pending.
 * @param task Callback transferred on acceptance.
 * @param due Earliest time the task is eligible to run.
 * @return A ticket or an empty result when rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket TaskRunner::TryPostCancelableAt(Task&& task, Deadline::TimePoint due) {
    return queue_.TryPostCancelableAt(std::move(task), due);
}

/**
 * @brief Enqueue immediate work on its selected worker group.
 * @param task Callback transferred on success.
 * @param traits Priority and worker requirements.
 * @return Success or an error describing rejection.
 * @throws std::bad_alloc If pending storage cannot be allocated.
 */
Result<void, std::errc> TaskRunner::TryPost(Task&& task, TaskTraits traits) {
    return PostWithTraits(std::move(task), std::nullopt, traits, nullptr);
}

/**
 * @brief Enqueue delayed work on its selected worker group.
 * @param task Callback transferred on success.
 * @param due Earliest execution time.
 * @param traits Priority and worker requirements.
 * @return Success or an error describing rejection.
 * @throws std::bad_alloc If pending storage cannot be allocated.
 */
Result<void, std::errc>
TaskRunner::TryPostAt(Task&& task, Deadline::TimePoint due, TaskTraits traits) {
    return PostWithTraits(std::move(task), due, traits, nullptr);
}

/**
 * @brief Enqueue cancellable immediate work on its selected worker group.
 * @param task Callback transferred on success.
 * @param traits Priority and worker requirements.
 * @return Ticket or an error describing rejection.
 * @throws std::bad_alloc If pending storage cannot be allocated.
 */
Result<TaskTicket, std::errc> TaskRunner::TryPostCancelable(Task&& task, TaskTraits traits) {
    TaskTicket ticket;
    const auto result = PostWithTraits(std::move(task), std::nullopt, traits, &ticket);
    return result ? Result<TaskTicket, std::errc>::Success(std::move(ticket))
                  : Result<TaskTicket, std::errc>::Failure(result.GetError());
}

/**
 * @brief Enqueue cancellable delayed work on its selected worker group.
 * @param task Callback transferred on success.
 * @param due Earliest execution time.
 * @param traits Priority and worker requirements.
 * @return Ticket or an error describing rejection.
 * @throws std::bad_alloc If pending storage cannot be allocated.
 */
Result<TaskTicket, std::errc>
TaskRunner::TryPostCancelableAt(Task&& task, Deadline::TimePoint due, TaskTraits traits) {
    TaskTicket ticket;
    const auto result = PostWithTraits(std::move(task), due, traits, &ticket);
    return result ? Result<TaskTicket, std::errc>::Success(std::move(ticket))
                  : Result<TaskTicket, std::errc>::Failure(result.GetError());
}

/**
 * @brief Resolve a queue after validating its priority and worker requirements.
 * @param traits Caller-provided scheduling requirements.
 * @return Borrowed queue or the reason why it is unavailable.
 */
Result<const TaskQueue*, std::errc> TaskRunner::QueueFor(TaskTraits traits) const noexcept {
    using QueueResult = Result<const TaskQueue*, std::errc>;
    // Reject invalid traits before the queue uses the values as bucket indexes.
    if (static_cast<std::size_t>(traits.priority_) >=
            Detail::TaskQueueState::dispatch_weights_.size() ||
        traits.shutdown_behavior_ > TaskShutdownBehavior::BLOCK_SHUTDOWN) {
        return QueueResult::Failure(std::errc::invalid_argument);
    }
    if (traits.may_block_ && !blocking_queue_) {
        return QueueResult::Failure(std::errc::operation_not_supported);
    }
    return QueueResult::Success(traits.may_block_ ? blocking_queue_.get() : &queue_);
}

/**
 * @brief Commit work to the queue and issue a ticket only when requested.
 * @param task Callback transferred on acceptance.
 * @param due Earliest execution time or empty for immediate eligibility.
 * @param traits Priority and worker requirements.
 * @param ticket Optional destination for a ticket.
 * @return Success or an error describing rejection.
 * @throws std::bad_alloc If pending storage cannot be allocated.
 */
Result<void, std::errc> TaskRunner::PostWithTraits(
    Task&&                             task,
    std::optional<Deadline::TimePoint> due,
    TaskTraits                         traits,
    TaskTicket*                        ticket) {
    using PostResult = Result<void, std::errc>;
    const auto queue = QueueFor(traits);
    if (!queue) {
        return PostResult::Failure(queue.GetError());
    }
    const auto& state  = queue.GetValue()->state_;
    const auto  result = TaskQueue::PostAt(state, std::move(task), due, traits);
    if (!result) {
        return PostResult::Failure(result.GetError());
    }
    if (ticket) {
        const auto& [deadline, id] = result.GetValue();
        *ticket = TaskTicket(state, deadline, id, Detail::TaskQueueState::BucketFor(traits));
    }
    return PostResult::Success();
}

/**
 * @brief Allocate an independently schedulable sequence on the existing queue.
 * @return Copyable serial posting handle.
 * @throws std::bad_alloc If the sequence cannot be allocated.
 */
SequencedTaskRunner TaskRunner::CreateSequencedTaskRunner() const {
    return SequencedTaskRunner(queue_.state_, TaskTraits{});
}

/**
 * @brief Bind a new serial sequence to one group and one priority.
 * @param traits Scheduling requirements for all work on the sequence.
 * @return Sequence or an error describing why the traits cannot be applied.
 * @throws std::bad_alloc If the sequence cannot be allocated.
 */
Result<SequencedTaskRunner, std::errc> TaskRunner::CreateSequencedTaskRunner(
    TaskTraits traits) const {
    using SequenceResult = Result<SequencedTaskRunner, std::errc>;
    const auto queue     = QueueFor(traits);
    if (!queue) {
        return SequenceResult::Failure(queue.GetError());
    }
    return SequenceResult::Success(SequencedTaskRunner(queue.GetValue()->state_, traits));
}

/**
 * @brief Compare this runner with the one serving the current worker.
 * @return True when executing on this runner.
 */
bool TaskRunner::IsRunningOnCurrentThread() const noexcept {
    const auto* worker = Detail::TaskWorkerContext::current_;
    return worker && &worker->runner_ == this;
}

/**
 * @brief Signal shutdown and release future work.
 */
void TaskRunner::Close() {
    if (blocking_queue_) {
        queue_.CloseTogether(*blocking_queue_);
    } else {
        queue_.Close();
    }
}

/**
 * @brief Publish closure and wait for policy blockers in both groups without joining workers.
 * @return Success or resource_deadlock_would_occur when a worker tries to wait on itself.
 */
Result<void, std::errc> TaskRunner::Shutdown() {
    using ShutdownResult = Result<void, std::errc>;
    if (IsRunningOnCurrentThread()) {
        return ShutdownResult::Failure(std::errc::resource_deadlock_would_occur);
    }
    Close();
    queue_.WaitForShutdown();
    if (blocking_queue_) {
        blocking_queue_->WaitForShutdown();
    }
    return ShutdownResult::Success();
}

/**
 * @brief Run callbacks until this worker group's queue finishes dispatch.
 * @param queue Queue for the ordinary or blocking group.
 */
void TaskRunner::Run(TaskQueue& queue) noexcept {
    Detail::TaskWorkerContext worker{*this, queue};
    Detail::TaskWorkerContext::current_ = &worker;
    while (auto work = queue.WaitTakeImpl(true)) {
        Detail::TaskSequenceState::current_ = work.sequence_.get();
        const ScopeExit releaseWork([&worker, &queue, &work]() noexcept {
            CHECK(worker.blocking_depth_ == 0);
            Detail::TaskSequenceState::current_ = nullptr;
            queue.FinishTask(work);
        });
        try {
            // An application exception ends only this callback and leaves the worker usable.
            std::move(work.callback_).Run();
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "Task threw an unknown exception");
        }
    }
    Detail::TaskWorkerContext::current_ = nullptr;
}

}  // namespace XOS::Common
