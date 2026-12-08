/**
 * @file task-queue.h
 * @brief Passes bounded, cancelable work between producers and consumers.
 */

#ifndef COMMON_THREAD_TASK_QUEUE_H
#define COMMON_THREAD_TASK_QUEUE_H

#include "task-ticket.h"
#include "task-traits.h"
#include "../functional/once-callback.h"
#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <system_error>
#include <utility>

namespace XOS::Common {

class AppleRunLoop;
class PosixIoRunLoop;
class RunLoop;
class WindowsIoRunLoop;
class WindowsRunLoop;
class ScopedBlockingCall;
class SequencedTaskRunner;
class TaskEnvironment;
class TaskRunner;

namespace Detail {
class TimerScheduler;
struct TaskDispatch;
struct TaskSequenceState;
struct TaskWorkerContext;
}

/**
 * @brief A bounded, thread-safe queue for immediate and scheduled move-only tasks.
 * @details The caller invokes returned tasks outside the queue. Close the queue and join
 *          its producers and consumers before destruction. Independent cancellation tickets
 *          may outlive the queue. Tasks are taken in deadline order, with FIFO order for
 *          equal deadlines.
 */
class TaskQueue final {
public:

    /**
     * @brief Work item transferred to a consumer for one invocation.
     */
    using Task = OnceCallback<void()>;

    /**
     * @brief Steady-clock instant at which a delayed task becomes eligible.
     */
    using TimePoint = Deadline::TimePoint;

    /**
     * @brief Construct an open, empty queue.
     * @param capacity Maximum pending task count, excluding tasks held by consumers.
     * @throws std::invalid_argument If the capacity is zero.
     * @throws std::bad_alloc If queue state cannot be allocated.
     */
    explicit TaskQueue(std::size_t capacity);

    /**
     * @brief Discard remaining callbacks once queue users have stopped.
     */
    ~TaskQueue();

    /**
     * @brief Disable copying of the queue owner.
     * @param other Queue that would otherwise be copied.
     */
    TaskQueue(const TaskQueue& other) = delete;

    /**
     * @brief Disable overwriting a queue through copy assignment.
     * @param other Queue that would otherwise be copied.
     * @return This queue.
     */
    TaskQueue& operator=(const TaskQueue& other) = delete;

    /**
     * @brief Enqueue a task without waiting for capacity.
     * @param task Task transferred on success and retained by the caller on rejection.
     * @return True if accepted. Empty tasks and full or closed queues are rejected.
     * @throws std::bad_alloc If queue storage cannot be allocated. The caller retains the task.
     */
    [[nodiscard]] bool TryPost(Task&& task);

    /**
     * @brief Enqueue a task that becomes eligible at a monotonic instant.
     * @param task Task transferred on success and retained by the caller on rejection.
     * @param due Earliest time a consumer can take the task.
     * @return True if accepted.
     * @throws std::bad_alloc If queue storage cannot be allocated. The caller retains the task.
     */
    [[nodiscard]] bool TryPostAt(Task&& task, TimePoint due);

    /**
     * @brief Enqueue work with a delay measured on the queue's clock at acceptance.
     * @param task Callback transferred only on success.
     * @param delay Nonpositive values are immediately eligible.
     * @return True when the task was accepted.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] bool TryPostDelayed(Task&& task, Deadline::Duration delay);

    /**
     * @brief Enqueue an immediate task and issue a cancellation ticket.
     * @param task Task transferred on success and retained by the caller on rejection.
     * @return Ticket for the accepted task, or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated. The caller retains the task.
     */
    [[nodiscard]] TaskTicket TryPostCancelable(Task&& task);

    /**
     * @brief Enqueue a scheduled task and issue a cancellation ticket.
     * @param task Task transferred on success and retained by the caller on rejection.
     * @param due Earliest time a consumer can take the task.
     * @return Ticket for the accepted task, or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated. The caller retains the task.
     */
    [[nodiscard]] TaskTicket TryPostCancelableAt(Task&& task, TimePoint due);

    /**
     * @brief Schedule work relative to queue acceptance and issue a cancellation ticket.
     * @param task Callback transferred only on success.
     * @param delay Nonpositive values are immediately eligible.
     * @return Ticket for accepted work or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelableDelayed(Task&& task, Deadline::Duration delay);

    /**
     * @brief Take the next pending task without waiting.
     * @return Owned task or an empty callback if no task is ready.
     */
    [[nodiscard]] Task TryTake();

    /**
     * @brief Wait for ready work or until the queue closes and drains.
     * @return Owned task or an empty callback once the closed queue is drained.
     */
    [[nodiscard]] Task WaitTake();

    /**
     * @brief Observe the earliest outstanding deadline for a nonblocking event pump.
     * @return Earliest deadline, or no value if nothing remains eligible for dispatch.
     * @details A producer can change the result after this call.
     */
    [[nodiscard]] std::optional<TimePoint> NextDeadline() const noexcept;

    /**
     * @brief Reject future posts, cancel tasks with future deadlines and keep ready work to drain.
     * @details Discarded callbacks are destroyed outside the queue lock on the calling thread.
     */
    void Close();

    /**
     * @brief Reject future posts and discard all pending work, including already ready work.
     * @details This can strengthen a previous Close(). Discarded callbacks are destroyed outside
     *          the queue lock. Tasks already taken by a consumer may finish.
     */
    void CloseAndDiscard();

private:

    friend class AppleRunLoop;
    friend class PosixIoRunLoop;
    friend class RunLoop;
    friend class WindowsIoRunLoop;
    friend class WindowsRunLoop;
    friend class ScopedBlockingCall;
    friend class SequencedTaskRunner;
    friend class TaskEnvironment;
    friend class TaskRunner;
    friend class TaskThread;
    friend class Detail::TimerScheduler;

    /**
     * @brief Initialize a queue controlled by an owner loop's clock.
     * @param capacity Maximum pending task count.
     * @param initialTime Starting virtual time, or empty for steady-clock scheduling.
     * @throws std::invalid_argument If the capacity is zero.
     * @throws std::bad_alloc If queue state cannot be allocated.
     */
    TaskQueue(std::size_t capacity, std::optional<TimePoint> initialTime);

    /**
     * @brief Bind or clear the wake operation for an owner-thread native pump.
     * @param context Native adapter that remains alive until the binding is cleared.
     * @param wake Nonblocking platform wake operation, or null to clear the binding.
     * @details The operation runs under the queue mutex. It must not dispatch callbacks or
     *          otherwise enter the queue. Bind before sharing handles and clear after closure.
     */
    void SetNativeWake(void* context, void (*wake)(void*) noexcept) noexcept;

    /**
     * @brief Dispatch the native timer source if its deadline precedes regular ready work.
     * @return True if the timer source was claimed and invoked on the owner.
     * @throws Any exception raised by a timer callback.
     */
    [[nodiscard]] bool TryDispatchNativeTimer();

    /**
     * @brief Claim the owner-thread timer source when due and its task deferral budget permits.
     * @return Borrowed timer dispatcher or empty work when idle or yielding to earlier tasks.
     * @pre The caller holds the queue mutex.
     */
    [[nodiscard]] Detail::TaskDispatch TakeNativeTimerLocked() noexcept;

    /**
     * @brief Deadline and insertion number identifying one accepted task.
     */
    using Key = std::pair<TimePoint, std::uint64_t>;

    /**
     * @brief Allocate an ordered entry and notify a waiting consumer.
     * @param state Queue kept alive by the caller during posting.
     * @param task Task transferred only on acceptance.
     * @param due Absolute execution time, or empty to apply the relative delay.
     * @param traits Valid scheduling traits for the receiving indexes.
     * @param sequence Logical sequence, or empty for a task any worker may claim.
     * @param delay Relative delay when due is empty.
     * @return Task key or the error explaining rejection.
     * @throws std::bad_alloc If storage cannot be allocated. The caller retains the task.
     */
    [[nodiscard]] static Result<Key, std::errc> PostAt(
        const std::shared_ptr<Detail::TaskQueueState>&    state,
        Task&&                                            task,
        std::optional<TimePoint>                          due,
        TaskTraits                                        traits   = {},
        const std::shared_ptr<Detail::TaskSequenceState>& sequence = {},
        Deadline::Duration                                delay    = {});

    /**
     * @brief Post using an absolute or relative deadline and issue a cancellation ticket.
     * @param task Callback transferred only on success.
     * @param due Absolute deadline, or empty to use the relative delay.
     * @param delay Time from acceptance when due is empty.
     * @return Ticket for accepted work or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket
    PostCancelable(Task&& task, std::optional<TimePoint> due, Deadline::Duration delay);

    /**
     * @brief Arm a timer or atomically move its existing queue entry.
     * @param state Queue retained by the owner while scheduling.
     * @param delay Relative delay measured against the queue's clock.
     * @param repeating True to require a strictly future deadline for periodic work.
     * @param replacement Callback for Start(), or null to preserve the existing callback.
     * @param ticket Internal timer ticket, updated only on success.
     * @param retired Receives a displaced callback for destruction after caller state is committed.
     * @return Empty status on success or the reason the operation was rejected.
     * @throws std::bad_alloc If a new task entry cannot be allocated.
     */
    [[nodiscard]] static std::errc ArmTimer(
        const std::shared_ptr<Detail::TaskQueueState>& state,
        Deadline::Duration                             delay,
        bool                                           repeating,
        Task*                                          replacement,
        TaskTicket&                                    ticket,
        Task&                                          retired);

    /**
     * @brief Read this queue's clock without changing it.
     * @return Current monotonic time in the queue's scheduling domain.
     */
    [[nodiscard]] TimePoint NowTicks() const noexcept;

    /**
     * @brief Move the virtual clock without dispatching callbacks.
     * @param delay Nonnegative increment, saturated at TimePoint::max().
     * @pre The queue uses virtual time and only its owning thread can advance it.
     */
    void AdvanceVirtualClock(Deadline::Duration delay) noexcept;

    /**
     * @brief Advance to an eligible deadline and claim one task as a single locked operation.
     * @param limit Latest deadline to consider.
     * @param advanceToLimit True to reach the limit when there is no eligible task.
     * @param canTake True if the caller has dispatch budget remaining.
     * @return Owned ready task or an empty success when no task is eligible. Returns
     *         resource_unavailable_try_again when another task would exceed the budget.
     * @pre The queue uses virtual time and only its owning thread drives it.
     */
    [[nodiscard]] Result<Task, std::errc>
    TakeVirtualUntil(TimePoint limit, bool advanceToLimit, bool canTake);

    /**
     * @brief Close two worker queues at the same monotonic instant.
     * @param other Distinct queue that shares this shutdown policy.
     */
    void CloseTogether(TaskQueue& other);

    /**
     * @brief Release canceled callbacks without invoking capture destructors under a lock.
     * @param state Closed queue retained throughout the operation.
     */
    static void DiscardClosedTasks(const std::shared_ptr<Detail::TaskQueueState>& state);

    /**
     * @brief Close a retained queue, detach canceled callbacks and notify consumers.
     * @param state Queue kept alive throughout shutdown.
     * @param discardReady True to cancel ready tasks as well as tasks with future deadlines.
     */
    static void CloseState(std::shared_ptr<Detail::TaskQueueState> state, bool discardReady);

    /**
     * @brief Wait for a task, optionally accounting for its execution through worker completion.
     * @param trackWorker True for pool workers that report completion through FinishTask().
     * @return Owned dispatch or an empty dispatch after shutdown.
     */
    [[nodiscard]] Detail::TaskDispatch WaitTakeImpl(bool trackWorker);

    /**
     * @brief Install worker group limits before starting consumers.
     * @param baseWorkers Normal number of execution slots.
     * @param maxCompensation Maximum extra slots backed by supplemental workers.
     * @param mayBlockThreshold Grace period for potentially blocking scopes.
     */
    void ConfigureWorkers(
        std::size_t        baseWorkers,
        std::size_t        maxCompensation,
        Deadline::Duration mayBlockThreshold) noexcept;

    /**
     * @brief Check whether the owning group enables blocking annotations.
     * @return True when supplemental worker slots may be requested.
     */
    [[nodiscard]] bool SupportsBlockingCompensation() const noexcept;

    /**
     * @brief Record a blocking scope or upgrade an outer scope's deadline.
     * @param worker Worker entering the scope.
     * @param willBlock True when compensation should apply immediately.
     * @return Desired number of supplemental threads, or zero when no startup is needed.
     * @pre Blocking compensation is enabled for this queue.
     */
    [[nodiscard]] std::size_t EnterBlocking(
        Detail::TaskWorkerContext& worker,
        bool                       willBlock) noexcept;

    /**
     * @brief Release a worker's compensation when its outer scope exits.
     * @param worker Worker leaving the scope.
     */
    void LeaveBlocking(Detail::TaskWorkerContext& worker) noexcept;

    /**
     * @brief Finish shutdown accounting and release any sequence occupied by this dispatch.
     * @param work Completed worker dispatch whose callback and captures have been destroyed.
     */
    void FinishTask(const Detail::TaskDispatch& work) noexcept;

    /**
     * @brief Wait until a closed queue has no outstanding work that blocks shutdown.
     * @pre Closure has been published.
     */
    void WaitForShutdown();

    /**
     * @brief Remove the selected ready task and claim its sequence with the state mutex held.
     * @param trackWorker True to include this claim in shutdown accounting.
     * @return Owned dispatch, or an empty dispatch when there is no ready work.
     */
    [[nodiscard]] Detail::TaskDispatch TakeLocked(bool trackWorker) noexcept;

    /**
     * @brief Queue state referenced weakly by independently held cancellation tickets.
     */
    const std::shared_ptr<Detail::TaskQueueState> state_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_QUEUE_H
