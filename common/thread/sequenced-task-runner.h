/**
 * @file sequenced-task-runner.h
 * @brief Posts nonoverlapping tasks to one logical sequence on a shared worker pool.
 */

#ifndef COMMON_THREAD_SEQUENCED_TASK_RUNNER_H
#define COMMON_THREAD_SEQUENCED_TASK_RUNNER_H

#include "task-queue.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace XOS::Common {

namespace Detail {
class HarmonyHostEventLooper;
class TaskReservation;
class TimerScheduler;
}

class AppleRunLoop;
class EventLooper;
class PosixIoRunLoop;
class RunLoop;
class WindowsIoRunLoop;
class WindowsRunLoop;

/**
 * @brief Copyable posting handle for a worker sequence or an owner-thread loop.
 * @details Immediate tasks run in acceptance order. Delayed tasks are eligible at their own
 *          deadlines and share the existing queue's deadline ordering. After dispatch, a
 *          callback and its capture destruction finish before the next callback starts.
 *          Every callback on this sequence uses the same priority, worker group and shutdown
 *          policy. Cancellation uses TaskTicket's capture destruction semantics. Workers can
 *          change between callbacks. A handle can outlive its pool or loop and keeps neither alive.
 */
class SequencedTaskRunner final {
public:

    /**
     * @brief Move-only callback transferred to the parent pool.
     */
    using Task = TaskQueue::Task;

    /**
     * @brief Construct an empty handle that rejects posts.
     */
    SequencedTaskRunner() noexcept = default;

    /**
     * @brief Schedule immediately eligible work on the sequence.
     * @param task Callback transferred on success and retained on rejection.
     * @return True if accepted within the pool's capacity.
     * @throws std::bad_alloc If indexing storage cannot be allocated.
     */
    [[nodiscard]] bool TryPost(Task&& task) const;

    /**
     * @brief Schedule a callback to become eligible at a monotonic instant.
     * @param task Callback transferred on success and retained on rejection.
     * @param due Earliest allowed execution time.
     * @return True if accepted within the pool's capacity.
     * @throws std::bad_alloc If indexing storage cannot be allocated.
     */
    [[nodiscard]] bool TryPostAt(Task&& task, Deadline::TimePoint due) const;

    /**
     * @brief Post immediate work and issue a cancellation ticket.
     * @param task Callback transferred on success and retained on rejection.
     * @return Ticket for accepted work or an empty ticket.
     * @throws std::bad_alloc If indexing storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelable(Task&& task) const;

    /**
     * @brief Schedule delayed work and issue a cancellation ticket.
     * @param task Callback transferred on success and retained on rejection.
     * @param due Earliest allowed execution time.
     * @return Ticket for accepted work or an empty ticket.
     * @throws std::bad_alloc If indexing storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelableAt(Task&& task, Deadline::TimePoint due) const;

    /**
     * @brief Check whether the caller is executing the sequence or owns the destination loop.
     * @return True inside a pooled sequence's callback or on a live loop's owning thread.
     */
    [[nodiscard]] bool RunsTasksInCurrentSequence() const noexcept;

private:

    friend class TaskRunner;
    friend class TaskThread;
    friend class AppleRunLoop;
    friend class EventLooper;
    friend class PosixIoRunLoop;
    friend class RunLoop;
    friend class WindowsIoRunLoop;
    friend class WindowsRunLoop;
    friend class Detail::HarmonyHostEventLooper;
    friend class Detail::TaskReservation;
    friend class Detail::TimerScheduler;

    /**
     * @brief Submit a task to this sequence while reserving a reply on its origin sequence.
     * @param worker Sequence receiving the work.
     * @param origin Sequence executing the caller.
     * @param task Background callback consumed by this call.
     * @param reply Origin callback consumed by this call.
     * @return Worker cancellation ticket or the submission error.
     * @throws std::bad_alloc If initial scheduling storage cannot be allocated.
     */
    friend Result<TaskTicket, std::errc> PostTaskAndReply(
        const SequencedTaskRunner& worker,
        const SequencedTaskRunner& origin,
        Task                       task,
        Task                       reply);

    /**
     * @brief Create a new sequence for a worker pool.
     * @param queue Receiving queue referenced weakly by the handle.
     * @param traits Fixed scheduling policy for callbacks on this sequence.
     * @throws std::bad_alloc If the idle sequence cannot be allocated.
     */
    SequencedTaskRunner(const std::shared_ptr<Detail::TaskQueueState>& queue, TaskTraits traits);

    /**
     * @brief Borrow an owner-thread loop without extending its lifetime.
     * @param queue Loop queue that receives posts.
     * @param owningThread Lifetime token of the thread responsible for dispatch.
     */
    SequencedTaskRunner(
        const std::shared_ptr<Detail::TaskQueueState>& queue,
        std::uint64_t                                  owningThread) noexcept;

    /**
     * @brief Commit work if the pool still accepts posts, optionally issuing a ticket.
     * @param task Callback transferred on acceptance.
     * @param due Earliest execution time, or empty for immediate eligibility.
     * @param ticket Optional destination for the new cancellation ticket.
     * @return Success or the error explaining rejection.
     * @throws std::bad_alloc If indexing storage cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc>
    Post(Task&& task, std::optional<Deadline::TimePoint> due, TaskTicket* ticket) const;

    // The queue is borrowed. A pooled sequence owns sequence state; a loop uses its thread token.

    /**
     * @brief Weak reference to the queue that owns admission and dispatch.
     */
    std::weak_ptr<Detail::TaskQueueState> queue_;

    /**
     * @brief Shared logical sequence state for pooled serial execution, empty for thread-bound
     * runners.
     */
    std::shared_ptr<Detail::TaskSequenceState> sequence_;

    /**
     * @brief Owner's physical thread token for a thread-bound runner, or zero otherwise.
     */
    std::uint64_t owning_thread_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_SEQUENCED_TASK_RUNNER_H
