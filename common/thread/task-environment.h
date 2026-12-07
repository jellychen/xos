/**
 * @file task-environment.h
 * @brief Drives an owner-thread task loop with a deterministic monotonic clock.
 */

#ifndef COMMON_THREAD_TASK_ENVIRONMENT_H
#define COMMON_THREAD_TASK_ENVIRONMENT_H

#include "run-loop.h"

#include <cstddef>
#include <optional>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Owns a RunLoop whose time advances only through test operations or Run().
 * @details Use the ordinary RunLoop posting and cancellation APIs for code under test.
 *          Drive and destroy this environment on the construction thread. Posting, cancellation,
 *          clock observations and loop quit requests can occur from other threads while the owner
 *          keeps it alive. Only this environment's loop uses the virtual time domain.
 */
class TaskEnvironment final {
public:

    /**
     * @brief Default callback budget for a single drive operation.
     */
    static constexpr std::size_t default_task_limit_ = 10'000;

    /**
     * @brief Create a virtual loop bound to the current thread.
     * @param capacity Positive maximum pending task count.
     * @param initialTime Initial virtual monotonic instant.
     * @throws std::invalid_argument If capacity is zero.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    explicit TaskEnvironment(std::size_t capacity = 1024, Deadline::TimePoint initialTime = {});

    /**
     * @brief Access the real posting interface backed by this virtual clock.
     * @return Borrowed loop valid until the environment is destroyed.
     */
    [[nodiscard]] RunLoop& GetRunLoop() noexcept;

    /**
     * @brief Read the virtual monotonic clock.
     * @return Current virtual time. Safe from any thread.
     */
    [[nodiscard]] Deadline::TimePoint NowTicks() const noexcept;

    /**
     * @brief Inspect the deadline of the earliest pending task that may still run.
     * @return Earliest deadline or no value when there is no eligible pending work.
     */
    [[nodiscard]] std::optional<Deadline::TimePoint> NextTaskTime() const noexcept;

    /**
     * @brief Move the virtual clock forward without executing tasks.
     * @param delta Nonnegative duration. Overflow saturates at TimePoint::max().
     * @return Success, invalid_argument for a negative duration, operation_not_permitted
     *         from another thread, or resource_deadlock_would_occur during active dispatch.
     */
    [[nodiscard]] Result<void, std::errc> AdvanceClock(Deadline::Duration delta) noexcept;

    /**
     * @brief Drain currently ready tasks without moving virtual time.
     * @param maxTasks Maximum number of callbacks to execute. Zero probes for eligible work.
     * @return Number of callbacks completed, resource_unavailable_try_again if the next would
     *         exceed the budget, or the thread and reentrancy errors of AdvanceClock().
     * @throws Any exception raised by a task. The loop remains driveable afterward.
     */
    [[nodiscard]] Result<std::size_t, std::errc> RunUntilIdle(
        std::size_t maxTasks = default_task_limit_);

    /**
     * @brief Visit deadlines up to a target time and execute the work due at each instant.
     * @param delta Nonnegative duration. Overflow saturates at TimePoint::max().
     * @param maxTasks Maximum number of callbacks to execute.
     * @return Number completed, invalid_argument for a negative delta, or a RunUntilIdle() error.
     * @details On success the clock reaches the target. On interruption, earlier callbacks and
     *          clock advances are retained. Budget exhaustion leaves the next task pending.
     * @throws Any exception raised by a task. The loop remains driveable afterward.
     */
    [[nodiscard]] Result<std::size_t, std::errc> FastForwardBy(
        Deadline::Duration delta,
        std::size_t        maxTasks = default_task_limit_);

    /**
     * @brief Advance through pending tasks and stop at the final executed deadline.
     * @param maxTasks Maximum number of callbacks to execute, including newly posted work.
     * @return Number completed or a RunUntilIdle() error.
     * @throws Any exception raised by a task. The loop remains driveable afterward.
     */
    [[nodiscard]] Result<std::size_t, std::errc> FastForwardUntilNoTasksRemain(
        std::size_t maxTasks = default_task_limit_);

private:

    /**
     * @brief Check the owning thread and the loop's drive guard.
     * @return Empty status or a thread or reentrancy error.
     */
    [[nodiscard]] std::errc CheckDrive() const noexcept;

    /**
     * @brief Dispatch up to the specified deadline without a wall-clock wait.
     * @param limit Latest instant to visit.
     * @param advanceToLimit True to reach the limit once work within it drains.
     * @param maxTasks Callback budget.
     * @return Number completed or a RunUntilIdle() error.
     * @throws Any exception raised by a task.
     */
    [[nodiscard]] Result<std::size_t, std::errc>
    Drive(Deadline::TimePoint limit, bool advanceToLimit, std::size_t maxTasks);

    /**
     * @brief Owner-thread loop with a virtual clock and its own pending queue.
     */
    RunLoop loop_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_ENVIRONMENT_H
