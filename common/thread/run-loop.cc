/**
 * @file run-loop.cc
 * @brief Runs a task queue on its owning thread and handles shutdown requests.
 */

#include "run-loop.h"
#include "sequence-token.h"
#include "../diagnostics/check.h"
#include "../functional/scope-exit.h"

#include <utility>

namespace XOS::Common {

/**
 * @brief Bind a new empty queue to the current thread.
 * @param capacity Maximum number of tasks that can be waiting.
 * @throws std::invalid_argument If the capacity is zero.
 */
RunLoop::RunLoop(std::size_t capacity) : RunLoop(capacity, std::nullopt) {
}

/**
 * @brief Create a queue and select its clock before publishing the owner loop.
 * @param capacity Maximum number of tasks that can be waiting.
 * @param initialTime Optional initial virtual time.
 * @throws std::invalid_argument If capacity is zero.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
RunLoop::RunLoop(std::size_t capacity, std::optional<Deadline::TimePoint> initialTime)
    : queue_(capacity, initialTime), owning_thread_(Detail::CurrentThreadToken()) {
}

/**
 * @brief Discard pending work after checking that dispatch has left the loop.
 */
RunLoop::~RunLoop() {
    CHECK(IsOnOwningThread());
    CHECK(!running_);
    Quit();
}

/**
 * @brief Borrow the loop queue for callbacks posted without accessing the RunLoop object.
 * @return Posting handle bound to the loop's owning thread.
 */
SequencedTaskRunner RunLoop::GetTaskRunner() const noexcept {
    return SequencedTaskRunner(queue_.state_, owning_thread_);
}

/**
 * @brief Transfer a task to the owning thread's queue.
 * @param task Task to post.
 * @return True when the queue took ownership.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool RunLoop::TryPost(Task&& task) {
    return queue_.TryPost(std::move(task));
}

/**
 * @brief Submit a delayed task to the owning thread's queue.
 * @param task Task to schedule.
 * @param due First eligible monotonic instant.
 * @return True when the queue took ownership.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool RunLoop::TryPostAt(Task&& task, Deadline::TimePoint due) {
    return queue_.TryPostAt(std::move(task), due);
}

/**
 * @brief Post delayed work on the loop's clock.
 * @param task Callback transferred only on acceptance.
 * @param delay Time from acceptance to eligibility.
 * @return True when the queue took ownership.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
bool RunLoop::TryPostDelayed(Task&& task, Deadline::Duration delay) {
    return queue_.TryPostDelayed(std::move(task), delay);
}

/**
 * @brief Post work and let the caller cancel it before a consumer takes the task.
 * @param task Callback transferred on acceptance.
 * @return A ticket or an empty result when rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket RunLoop::TryPostCancelable(Task&& task) {
    return queue_.TryPostCancelable(std::move(task));
}

/**
 * @brief Schedule work and let the caller cancel it while pending.
 * @param task Callback transferred on acceptance.
 * @param due Earliest time the task is eligible to run.
 * @return A ticket or an empty result when rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket RunLoop::TryPostCancelableAt(Task&& task, Deadline::TimePoint due) {
    return queue_.TryPostCancelableAt(std::move(task), due);
}

/**
 * @brief Post cancellable work on the loop's relative clock.
 * @param task Callback transferred only on acceptance.
 * @param delay Time from acceptance to eligibility.
 * @return A ticket or an empty result when rejected.
 * @throws std::bad_alloc If queue storage cannot be allocated.
 */
TaskTicket RunLoop::TryPostCancelableDelayed(Task&& task, Deadline::Duration delay) {
    return queue_.TryPostCancelableDelayed(std::move(task), delay);
}

/**
 * @brief Run eligible work until the queue closes and drains.
 * @throws Any exception raised by a task.
 */
void RunLoop::Run() {
    CHECK(IsOnOwningThread());
    CHECK(!running_);
    running_ = true;
    const ScopeExit reset([this]() noexcept { running_ = false; });

    // WaitTake releases the queue lock before returning a callback to application code.
    while (auto task = queue_.WaitTake()) {
        std::move(task).Run();
    }
}

/**
 * @brief Run ready work without waiting for a future deadline.
 * @return Number of callbacks executed.
 * @throws Any exception raised by a task.
 */
std::size_t RunLoop::RunUntilIdle() {
    CHECK(IsOnOwningThread());
    CHECK(!running_);
    running_ = true;
    const ScopeExit reset([this]() noexcept { running_ = false; });

    // Recheck the queue after each callback because it can post more work or request shutdown.
    std::size_t dispatched = 0;
    while (auto task = queue_.TryTake()) {
        std::move(task).Run();
        ++dispatched;
    }
    return dispatched;
}

/**
 * @brief Close the queue and discard anything still pending.
 */
void RunLoop::Quit() {
    queue_.CloseAndDiscard();
}

/**
 * @brief Close the queue while allowing ready work to drain.
 */
void RunLoop::QuitWhenIdle() {
    queue_.Close();
}

/**
 * @brief Read the clock used to interpret scheduling deadlines on this loop.
 * @return Virtual time in a test environment or the steady-clock sample.
 */
Deadline::TimePoint RunLoop::NowTicks() const noexcept {
    return queue_.NowTicks();
}

/**
 * @brief Compare the caller's thread identity with the owning thread.
 * @return True on the owning thread.
 */
bool RunLoop::IsOnOwningThread() const noexcept {
    return owning_thread_ == Detail::CurrentThreadToken();
}

}  // namespace XOS::Common
