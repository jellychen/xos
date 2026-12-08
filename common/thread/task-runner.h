/**
 * @file task-runner.h
 * @brief Runs immediate and delayed tasks on a dedicated sequence or worker pool.
 */

#ifndef COMMON_THREAD_TASK_RUNNER_H
#define COMMON_THREAD_TASK_RUNNER_H

#include "sequenced-task-runner.h"
#include "task-runner-options.h"
#include "../synchronization/mutex.h"

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <vector>

namespace XOS::Common {

class ScopedBlockingCall;

/**
 * @brief Owns worker threads that execute bounded, asynchronous work.
 * @details Use one worker when tasks need to run serially on the same thread.
 *          Multiple workers may execute concurrently. The owner must outlive all producers.
 */
class TaskRunner final {
public:

    /**
     * @brief Callback accepted by the runner.
     */
    using Task = TaskQueue::Task;

    /**
     * @brief Start the requested number of worker threads.
     * @param workers Positive number of workers. One creates a single-thread sequence.
     * @param capacity Positive maximum number of pending tasks.
     * @throws std::invalid_argument If either argument is zero.
     * @throws std::system_error If a worker cannot start.
     * @throws std::bad_alloc If initial storage cannot be allocated.
     */
    TaskRunner(std::size_t workers, std::size_t capacity);

    /**
     * @brief Start worker groups with optional compensation for annotated blocking scopes.
     * @param options Thread, pending work and compensation limits per group.
     * @throws std::invalid_argument If group limits or the compensation threshold are invalid.
     * @throws std::length_error If the requested group sizes cannot be represented.
     * @throws std::system_error If a worker cannot start.
     * @throws std::bad_alloc If initial storage cannot be allocated.
     */
    explicit TaskRunner(const TaskRunnerOptions& options);

    /**
     * @brief Close both queues and join every worker, including those with continuing tasks.
     * @pre Destroy from an external thread. A worker may request shutdown with Close().
     */
    ~TaskRunner();

    /**
     * @brief Post work for asynchronous execution.
     * @param task Move-only work item, retained by the caller on rejection.
     * @return True when the runner accepted the task.
     * @throws std::bad_alloc If the task could not be queued.
     */
    [[nodiscard]] bool TryPost(Task&& task);

    /**
     * @brief Schedule work for an absolute monotonic time.
     * @param task Move-only work item, retained by the caller on rejection.
     * @param due Earliest execution time on the steady clock.
     * @return True when the runner accepted the task.
     * @throws std::bad_alloc If the task could not be queued.
     */
    [[nodiscard]] bool TryPostAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Post immediately eligible work and obtain a cancellation ticket.
     * @param task Callback transferred on success and retained on rejection.
     * @return Ticket for an accepted task, or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelable(Task&& task);

    /**
     * @brief Schedule cancellable work at a monotonic instant.
     * @param task Callback transferred on success and retained on rejection.
     * @param due Earliest time the task may run.
     * @return Ticket for an accepted task, or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelableAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Post immediate work with an explicit priority and worker requirements.
     * @param task Move-only callback transferred only on success.
     * @param traits Scheduling requirements.
     * @return Success or a posting error. An unavailable worker group reports
     *         operation_not_supported, a closed queue reports operation_canceled, a full queue
     *         reports no_buffer_space, an empty callback or invalid scheduling policy reports
     *         invalid_argument, and identifier exhaustion reports value_too_large.
     * @throws std::bad_alloc If pending storage cannot be allocated.
     * @details Within a worker group, ready priorities are served in weighted rounds to
     *          bound the number of claims ahead of continuously eligible lower priorities.
     *          Priority governs claims. Callbacks run to completion and may run concurrently.
     */
    [[nodiscard]] Result<void, std::errc> TryPost(Task&& task, TaskTraits traits);

    /**
     * @brief Schedule work with explicit traits for a monotonic deadline.
     * @param task Move-only callback transferred only on success.
     * @param due Earliest execution time on the steady clock.
     * @param traits Scheduling requirements.
     * @return Success or a posting error as described by TryPost(Task&&, TaskTraits).
     * @throws std::bad_alloc If pending storage cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc>
    TryPostAt(Task&& task, Deadline::TimePoint due, TaskTraits traits);

    /**
     * @brief Post immediately eligible work with explicit traits and cancellation.
     * @param task Move-only callback transferred only on success.
     * @param traits Scheduling requirements.
     * @return Cancellation ticket or a posting error as described by TryPost(Task&&, TaskTraits).
     * @throws std::bad_alloc If pending storage cannot be allocated.
     */
    [[nodiscard]] Result<TaskTicket, std::errc> TryPostCancelable(Task&& task, TaskTraits traits);

    /**
     * @brief Schedule cancellable work with explicit traits for a monotonic deadline.
     * @param task Move-only callback transferred only on success.
     * @param due Earliest execution time on the steady clock.
     * @param traits Scheduling requirements.
     * @return Cancellation ticket or a posting error as described by TryPost(Task&&, TaskTraits).
     * @throws std::bad_alloc If pending storage cannot be allocated.
     */
    [[nodiscard]] Result<TaskTicket, std::errc>
    TryPostCancelableAt(Task&& task, Deadline::TimePoint due, TaskTraits traits);

    /**
     * @brief Create an independent serial sequence using this pool's worker threads.
     * @return Copyable posting handle sharing the pool's pending task limit.
     * @throws std::bad_alloc If sequence storage cannot be allocated.
     */
    [[nodiscard]] SequencedTaskRunner CreateSequencedTaskRunner() const;

    /**
     * @brief Create a serial sequence with fixed scheduling traits.
     * @param traits Priority, worker group and shutdown policy for every callback on the sequence.
     * @return Sequence handle, invalid_argument for invalid traits, or operation_not_supported
     *         for an unavailable worker group.
     * @throws std::bad_alloc If sequence storage cannot be allocated.
     */
    [[nodiscard]] Result<SequencedTaskRunner, std::errc> CreateSequencedTaskRunner(
        TaskTraits traits) const;

    /**
     * @brief Check whether the calling thread is executing work owned by this runner.
     * @return True while a task or its captures run or are destroyed on this runner.
     */
    [[nodiscard]] bool IsRunningOnCurrentThread() const noexcept;

    /**
     * @brief Reject future posts and apply a shared shutdown cutoff in both worker groups.
     * @details Ready BLOCK_SHUTDOWN work and already claimed work may continue. Other pending
     *          callbacks are released outside queue locks. This can be called by a worker.
     */
    void Close();

    /**
     * @brief Close both groups and wait for the work required by their shutdown policies.
     * @return Success when drainable BLOCK_SHUTDOWN work and claimed BLOCK_SHUTDOWN and
     *         SKIP_ON_SHUTDOWN work have finished, or resource_deadlock_would_occur if
     *         called from this runner's worker.
     * @details May be called again or concurrently by threads that keep the runner alive.
     *          Claimed CONTINUE_ON_SHUTDOWN work may still run after this method returns.
     *          Drainable work still needs an available worker in its group.
     *          Keep resources used by continuing callbacks alive through their completion.
     *          Destruction joins every worker.
     */
    [[nodiscard]] Result<void, std::errc> Shutdown();

private:

    friend class ScopedBlockingCall;

    /**
     * @brief Start worker threads consuming a single group queue.
     * @param queue Group queue that outlives every started thread.
     * @param count Number of new workers.
     * @throws std::system_error If a worker cannot start.
     */
    void StartWorkers(TaskQueue& queue, std::size_t count);

    /**
     * @brief Start bounded supplemental threads on demand and retain them for later scopes.
     * @param queue Worker group whose blocking scope requested help.
     * @param wanted Total supplemental threads presently useful to that group.
     * @details Thread creation failure leaves the existing workers available.
     */
    void EnsureCompensationWorkers(TaskQueue& queue, std::size_t wanted) noexcept;

    /**
     * @brief Close the work queue and join the workers that were started.
     */
    void CloseAndJoin();

    /**
     * @brief Consume group tasks until shutdown and report unhandled callback exceptions.
     * @param queue Group queue used for the whole worker lifetime.
     */
    void Run(TaskQueue& queue) noexcept;

    /**
     * @brief Resolve the queue for validated scheduling requirements.
     * @param traits Priority, shutdown policy and worker requirements supplied by the caller.
     * @return Borrowed queue, invalid_argument, or operation_not_supported.
     */
    [[nodiscard]] Result<const TaskQueue*, std::errc> QueueFor(TaskTraits traits) const noexcept;

    /**
     * @brief Post work to its selected group and optionally issue a cancellation ticket.
     * @param task Move-only callback transferred only on success.
     * @param due Deadline or empty for immediate eligibility.
     * @param traits Scheduling requirements.
     * @param ticket Optional destination for a new ticket.
     * @return Success or the error explaining rejection.
     * @throws std::bad_alloc If pending storage cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc> PostWithTraits(
        Task&&                             task,
        std::optional<Deadline::TimePoint> due,
        TaskTraits                         traits,
        TaskTicket*                        ticket);

    /**
     * @brief Ordinary work queue. It outlives all worker threads.
     */
    TaskQueue queue_;

    /**
     * @brief Independent queue for tasks that may block, when configured.
     */
    std::unique_ptr<TaskQueue> blocking_queue_;

    // Thread storage can grow from a worker during shutdown. The destructor joins outside this
    // mutex, so the active worker can still request helpers to drain its group's ready work.

    /**
     * @brief Guards worker creation and transfer of thread handles during shutdown.
     */
    Mutex workers_mutex_;

    /**
     * @brief Owned thread handles retained until shutdown joins them.
     */
    std::vector<std::thread> workers_;

    /**
     * @brief Additional ordinary workers started to compensate for blocking scopes.
     */
    std::size_t ordinary_compensation_count_ = 0;

    /**
     * @brief Additional blocking-lane workers started for nested blocking scopes.
     */
    std::size_t blocking_compensation_count_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_RUNNER_H
