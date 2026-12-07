/**
 * @file task-environment.cc
 * @brief Advances a test loop using deadlines in its isolated monotonic time domain.
 */

#include "task-environment.h"
#include "../functional/scope-exit.h"

#include <utility>

namespace XOS::Common {

/**
 * @brief Create a RunLoop with an explicit starting time.
 * @param capacity Maximum pending task count.
 * @param initialTime Initial virtual time.
 * @throws std::invalid_argument If capacity is zero.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskEnvironment::TaskEnvironment(std::size_t capacity, Deadline::TimePoint initialTime)
    : loop_(capacity, initialTime) {
}

/**
 * @brief Borrow the environment's posting and quit interface.
 * @return Loop valid until environment destruction.
 */
RunLoop& TaskEnvironment::GetRunLoop() noexcept {
    return loop_;
}

/**
 * @brief Read virtual time from the scheduling queue.
 * @return Current virtual time.
 */
Deadline::TimePoint TaskEnvironment::NowTicks() const noexcept {
    return loop_.NowTicks();
}

/**
 * @brief Inspect the next pending task without advancing time or taking work.
 * @return Earliest deadline or an empty value.
 */
std::optional<Deadline::TimePoint> TaskEnvironment::NextTaskTime() const noexcept {
    return loop_.queue_.NextDeadline();
}

/**
 * @brief Move the virtual clock without running callbacks.
 * @param delta Nonnegative time increment.
 * @return Success or an input, ownership or reentrancy error.
 */
Result<void, std::errc> TaskEnvironment::AdvanceClock(Deadline::Duration delta) noexcept {
    using AdvanceResult = Result<void, std::errc>;
    if (delta < Deadline::Duration::zero()) {
        return AdvanceResult::Failure(std::errc::invalid_argument);
    }
    if (const auto error = CheckDrive(); error != std::errc{}) {
        return AdvanceResult::Failure(error);
    }
    loop_.queue_.AdvanceVirtualClock(delta);
    return AdvanceResult::Success();
}

/**
 * @brief Dispatch ready work at the current virtual instant.
 * @param maxTasks Callback budget.
 * @return Number completed or a drive error.
 * @throws Any exception raised by a task.
 */
Result<std::size_t, std::errc> TaskEnvironment::RunUntilIdle(std::size_t maxTasks) {
    return Drive(NowTicks(), false, maxTasks);
}

/**
 * @brief Dispatch work while advancing to a relative target.
 * @param delta Nonnegative time increment.
 * @param maxTasks Callback budget.
 * @return Number completed or an input or drive error.
 * @throws Any exception raised by a task.
 */
Result<std::size_t, std::errc> TaskEnvironment::FastForwardBy(
    Deadline::Duration delta,
    std::size_t        maxTasks) {
    if (delta < Deadline::Duration::zero()) {
        return Result<std::size_t, std::errc>::Failure(std::errc::invalid_argument);
    }
    return Drive(Deadline::After(delta, NowTicks()).GetTimePoint(), true, maxTasks);
}

/**
 * @brief Dispatch work through the last deadline without jumping to an unused time.
 * @param maxTasks Callback budget.
 * @return Number completed or a drive error.
 * @throws Any exception raised by a task.
 */
Result<std::size_t, std::errc> TaskEnvironment::FastForwardUntilNoTasksRemain(
    std::size_t maxTasks) {
    return Drive(Deadline::TimePoint::max(), false, maxTasks);
}

/**
 * @brief Guard the thread-affine clock and shared RunLoop drive state.
 * @return Empty status or a thread or reentrancy error.
 */
std::errc TaskEnvironment::CheckDrive() const noexcept {
    if (!loop_.IsOnOwningThread()) {
        return std::errc::operation_not_permitted;
    }
    if (loop_.running_) {
        return std::errc::resource_deadlock_would_occur;
    }
    return {};
}

/**
 * @brief Claim eligible work and execute callbacks outside the scheduling lock.
 * @param limit Latest instant to visit.
 * @param advanceToLimit True to reach the limit after eligible callbacks drain.
 * @param maxTasks Callback budget.
 * @return Number completed or a drive error. Budget exhaustion leaves pending work queued.
 * @throws Any exception raised by a task.
 */
Result<std::size_t, std::errc>
TaskEnvironment::Drive(Deadline::TimePoint limit, bool advanceToLimit, std::size_t maxTasks) {
    using DriveResult = Result<std::size_t, std::errc>;
    if (const auto error = CheckDrive(); error != std::errc{}) {
        return DriveResult::Failure(error);
    }
    loop_.running_ = true;
    const ScopeExit reset([this]() noexcept { loop_.running_ = false; });
    std::size_t     completed = 0;
    for (;;) {
        auto next = loop_.queue_.TakeVirtualUntil(limit, advanceToLimit, completed < maxTasks);
        if (!next) {
            return DriveResult::Failure(next.GetError());
        }
        auto& task = next.GetValue();
        if (!task) {
            return DriveResult::Success(completed);
        }
        std::move(task).Run();
        ++completed;
    }
}

}  // namespace XOS::Common
