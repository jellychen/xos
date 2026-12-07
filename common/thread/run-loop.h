/**
 * @file run-loop.h
 * @brief Dispatches immediate and scheduled work on the thread that owns the loop.
 */

#ifndef COMMON_THREAD_RUN_LOOP_H
#define COMMON_THREAD_RUN_LOOP_H

#include "sequenced-task-runner.h"
#include "task-queue.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace XOS::Common {

class TaskEnvironment;

namespace Detail {
class TimerScheduler;
}

/**
 * @brief Drives a bounded task queue on an existing thread.
 * @details Construct, drive and destroy the loop on one thread. Producers may post work and
 *          request shutdown from other threads while the loop owner keeps the object alive.
 *          A shutdown request permanently closes the queue. The loop does not pump OS events.
 */
class RunLoop final {
public:

    /**
     * @brief Move-only task dispatched by the owning thread.
     */
    using Task = TaskQueue::Task;

    /**
     * @brief Create a loop bound to the calling thread.
     * @param capacity Positive maximum number of pending tasks, including reserved replies.
     * @throws std::invalid_argument If the capacity is zero.
     */
    explicit RunLoop(std::size_t capacity);

    /**
     * @brief Check the owning thread and release pending work.
     * @pre Destruction occurs on the owning thread after all producers have stopped using the loop.
     */
    ~RunLoop();

    /**
     * @brief Obtain a copyable posting handle that may outlive the loop.
     * @return Handle that rejects posts after loop shutdown or destruction.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Submit work for execution on the owning thread.
     * @param task Callback transferred on success and retained by the caller on rejection.
     * @return True when accepted.
     * @throws std::bad_alloc If the task cannot be queued.
     */
    [[nodiscard]] bool TryPost(Task&& task);

    /**
     * @brief Schedule work to become eligible at a monotonic instant.
     * @param task Callback transferred on success and retained by the caller on rejection.
     * @param due Earliest execution time.
     * @return True when accepted.
     * @throws std::bad_alloc If the task cannot be queued.
     */
    [[nodiscard]] bool TryPostAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Schedule work after a delay on this loop's clock.
     * @param task Callback transferred on success and retained on rejection.
     * @param delay Time from acceptance, with nonpositive delays immediately eligible.
     * @return True when accepted.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] bool TryPostDelayed(Task&& task, Deadline::Duration delay);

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
     * @brief Schedule cancellable work after a delay on this loop's clock.
     * @param task Callback transferred on success and retained on rejection.
     * @param delay Time from acceptance, with nonpositive delays immediately eligible.
     * @return A cancellation ticket or an empty ticket on rejection.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelableDelayed(Task&& task, Deadline::Duration delay);

    /**
     * @brief Wait for and dispatch tasks until the loop is closed.
     * @details A loop owned by a TaskEnvironment advances virtual time when idle with scheduled
     *          work. With an empty open queue, Run() still waits for a post or a quit request.
     * @pre Call on the owning thread outside an active dispatch on this loop.
     * @throws Any exception raised by a task. The caller may drive the loop again afterward.
     */
    void Run();

    /**
     * @brief Dispatch currently eligible work until the queue has none ready.
     * @return Number of tasks executed.
     * @pre Call on the owning thread outside an active dispatch on this loop.
     * @throws Any exception raised by a task. The caller may drive the loop again afterward.
     */
    std::size_t RunUntilIdle();

    /**
     * @brief Stop accepting work and discard pending tasks.
     * @details A task already taken by the owning thread may finish. Safe from any thread.
     */
    void Quit();

    /**
     * @brief Stop accepting work and drain tasks ready at the time of the request.
     * @details Scheduled tasks with future deadlines are discarded. Safe from any thread.
     */
    void QuitWhenIdle();

    /**
     * @brief Read the clock used for posting, dispatch and the quit cutoff.
     * @return A monotonic time point in this loop's time domain. Safe from any thread.
     */
    [[nodiscard]] Deadline::TimePoint NowTicks() const noexcept;

    /**
     * @brief Check the thread that owns this loop.
     * @return True when called on the thread that constructed the loop.
     */
    [[nodiscard]] bool IsOnOwningThread() const noexcept;

private:

    friend class TaskEnvironment;
    friend class Detail::TimerScheduler;

    /**
     * @brief Bind an owner loop to a real or virtual scheduling clock.
     * @param capacity Positive pending task limit.
     * @param initialTime Starting virtual time, or empty for the system steady clock.
     * @throws std::invalid_argument If capacity is zero.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    RunLoop(std::size_t capacity, std::optional<Deadline::TimePoint> initialTime);

    /**
     * @brief Pending work shared by producers and the dispatch thread.
     */
    TaskQueue queue_;

    /**
     * @brief Sole thread allowed to drive or destroy the loop.
     */
    const std::uint64_t owning_thread_;

    /**
     * @brief Owning-thread guard against recursively running or destroying this loop.
     */
    bool running_ = false;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_RUN_LOOP_H
