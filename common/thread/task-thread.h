/**
 * @file task-thread.h
 * @brief Starts a dedicated thread that dispatches tasks and timers.
 */

#ifndef COMMON_THREAD_TASK_THREAD_H
#define COMMON_THREAD_TASK_THREAD_H

#include "sequenced-task-runner.h"
#include "../timer/timer.h"
#include "../types/result.h"

#include <concepts>
#include <cstddef>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>

namespace XOS::Common {

/**
 * @brief Owns a real worker thread and its bounded task loop.
 * @details Posting and shutdown may be concurrent while the owner is alive. Each callback
 *          runs on the same thread. Use the copyable posting handle when the owner may go
 *          away. Cleanup releases unclaimed work and joins the thread whenever destruction
 *          happens off the worker.
 */
class TaskThread final {
public:

    /**
     * @brief A move-only callback executed by the worker.
     */
    using Task = SequencedTaskRunner::Task;

    /**
     * @brief Started worker or its initialization error.
     */
    using StartResult = Result<std::unique_ptr<TaskThread>, std::error_code>;

    /**
     * @brief Selects which queued tasks survive a stop request.
     */
    enum class StopMode {
        /**
         * @brief Drain queued tasks whose deadlines have already arrived.
         */
        DRAIN_READY,
        /**
         * @brief Discard all tasks the worker has not claimed.
         */
        DISCARD_PENDING,
    };

    /**
     * @brief Start a worker and wait for its posting and timer handles to be installed.
     * @param capacity Positive limit on queued tasks, including delayed tasks.
     * @return Started worker or the error explaining why initialization failed.
     */
    [[nodiscard]] static StartResult Start(std::size_t capacity = 1024);

    /**
     * @brief Discard pending work and join the worker.
     * @details When the worker destroys its own owner, the current callback can finish and
     *          the worker releases its resources on exit.
     */
    ~TaskThread();

    /**
     * @brief Borrow a posting handle that is independent of the owner.
     * @return Handle that rejects posts after the queue closes.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Get the task runner registered on the calling thread's event loop.
     * @return A copyable posting handle, or an empty handle outside an event loop.
     */
    [[nodiscard]] static SequencedTaskRunner CurrentTaskRunner() noexcept;

    /**
     * @brief Get the timer queue registered on the calling thread's event loop.
     * @return Timer borrowed for the lifetime of this thread's loop, or null without a loop.
     */
    [[nodiscard]] static Timer* CurrentTimer() noexcept;

    /**
     * @brief Check whether the caller is this thread's worker.
     * @return True on the task thread.
     */
    [[nodiscard]] bool IsCurrentThread() const noexcept;

    /**
     * @brief Post work that is immediately eligible.
     * @param task Callback transferred on acceptance and retained on rejection.
     * @return True if accepted within the queue's capacity.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] bool TryPost(Task&& task) const;

    /**
     * @brief Construct and post a callback directly from a callable.
     * @tparam Callable Type of the target.
     * @param callable Callable copied or moved into the task.
     * @return True if the queue accepted the task.
     * @throws Any exception from creating or queuing the task.
     */
    template <class Callable>
        requires(
            !std::same_as<std::remove_cvref_t<Callable>, Task> &&
            std::constructible_from<Task, Callable>)
    [[nodiscard]] bool TryPost(Callable&& callable) const {
        return TryPost(Task(std::forward<Callable>(callable)));
    }

    /**
     * @brief Post work for a relative steady-clock deadline.
     * @param task Callback transferred on acceptance and retained on rejection.
     * @param delay Time before the task is eligible. Nonpositive delays are immediately eligible.
     * @return True if accepted within the queue's capacity.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] bool TryPostDelayed(Task&& task, Deadline::Duration delay) const;

    /**
     * @brief Construct and post delayed work directly from a callable.
     * @tparam Callable Type of the target.
     * @param callable Callable copied or moved into the task.
     * @param delay Time before the task is eligible.
     * @return True if the queue accepted the task.
     * @throws Any exception from creating or queuing the task.
     */
    template <class Callable>
        requires(
            !std::same_as<std::remove_cvref_t<Callable>, Task> &&
            std::constructible_from<Task, Callable>)
    [[nodiscard]] bool TryPostDelayed(Callable&& callable, Deadline::Duration delay) const {
        return TryPostDelayed(Task(std::forward<Callable>(callable)), delay);
    }

    /**
     * @brief Close the posting queue and wake the worker without joining.
     * @param mode Whether to drain ready tasks or discard all pending work.
     * @details Future tasks and unclaimed timer callbacks are canceled. A claimed callback may
     *          finish. Discarded task captures are released on the calling thread outside queue
     *          locks. DISCARD_PENDING can strengthen an earlier drain request.
     */
    void RequestStop(StopMode mode = StopMode::DRAIN_READY) noexcept;

    /**
     * @brief Wait for the worker and its event loop to finish.
     * @return Success or resource_deadlock_would_occur if the worker calls Join() on itself.
     * @details Request shutdown separately before waiting for an idle, open worker.
     */
    [[nodiscard]] Result<void, std::error_code> Join();

    /**
     * @brief Request shutdown and wait for completion.
     * @param mode Whether to finish ready tasks or discard all pending work.
     * @return Join status. On the worker, shutdown is requested before the self-join error returns.
     */
    [[nodiscard]] Result<void, std::error_code> Stop(StopMode mode = StopMode::DRAIN_READY);

private:

    /**
     * @brief Create an owner for a worker that has yet to start.
     */
    TaskThread() = default;

    /**
     * @brief Posting handle published before Start() returns.
     */
    SequencedTaskRunner runner_;

    /**
     * @brief Serializes concurrent joins.
     */
    std::mutex join_mutex_;

    /**
     * @brief Dedicated worker. Its dispatch code owns the loop independently of this object.
     */
    std::thread worker_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_TASK_THREAD_H
