/**
 * @file run-loop.h
 * @brief Integrates bounded Common tasks into the owning Win32 message loop.
 */

#ifndef COMMON_THREAD_BACKEND_WINDOWS_RUN_LOOP_H
#define COMMON_THREAD_BACKEND_WINDOWS_RUN_LOOP_H

#include "../../sequenced-task-runner.h"

#include <chrono>
#include <cstddef>
#include <memory>

namespace XOS::Common {

/**
 * @brief Connects a task queue to the current thread's Win32 message queue.
 * @details The host drives its native message loop through DispatchMessage. This adapter
 *          leaves that loop running on shutdown and yields between bounded batches.
 *          A nested message loop entered by one of its callbacks defers further tasks from
 *          this adapter until that callback returns. Task exceptions are logged and dispatch
 *          continues. Construct and destroy on the same thread. Calls made directly on the
 *          adapter must finish before destruction. Handles from GetTaskRunner can outlive it.
 */
class WindowsRunLoop final {
public:

    /**
     * @brief Move-only callback executed on the host's run loop thread.
     */
    using Task = TaskQueue::Task;

    /**
     * @brief Dispatch a bounded batch from the current Win32 thread's native message queue.
     * @param timeout Maximum wait when no messages are pending.
     * @return False when the thread receives WM_QUIT or the native wait fails.
     */
    [[nodiscard]] static bool PumpNativeMessages(std::chrono::milliseconds timeout);

    /**
     * @brief Create a message-only window on the current thread.
     * @param capacity Positive maximum number of pending tasks.
     * @throws std::invalid_argument If the capacity is zero.
     * @throws std::bad_alloc If queue or adapter storage cannot be allocated.
     * @throws std::system_error If the message window or a native timer cannot be created.
     */
    explicit WindowsRunLoop(std::size_t capacity);

    /**
     * @brief Discard unclaimed work and unregister the native window and timers.
     * @pre The calling thread owns the run loop and is outside a callback from this adapter.
     */
    ~WindowsRunLoop();

    /**
     * @brief Borrow the host queue as a sequence for cross-thread task posting.
     * @return Handle that wakes the native loop on accepted posts and rejects posts after close.
     * @details The handle does not retain the adapter or host loop and can outlive both.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Post work and wake the native loop from any thread.
     * @param task Callback transferred on acceptance and retained on rejection.
     * @return True if queued.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] bool TryPost(Task&& task);

    /**
     * @brief Post delayed work and update the native wake time if needed.
     * @param task Callback transferred on acceptance and retained on rejection.
     * @param due Earliest eligible steady-clock time.
     * @return True if queued.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] bool TryPostAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Post ready work from any thread and return its cancellation ticket.
     * @param task Callback transferred on acceptance and retained on rejection.
     * @return Ticket or an empty value if rejected.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelable(Task&& task);

    /**
     * @brief Post delayed cancellable work and wake the host to process the new deadline.
     * @param task Callback transferred on acceptance and retained on rejection.
     * @param due Earliest eligible steady-clock time.
     * @return Ticket or an empty value if rejected.
     * @throws std::bad_alloc If queue storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelableAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Stop task dispatch and discard unclaimed work without stopping the host event loop.
     * @details Safe from any thread. An already claimed callback can finish.
     */
    void Quit();

    /**
     * @brief Stop accepting work and drain callbacks that were ready at shutdown.
     * @details Safe from any thread. The host must continue driving its loop until ready work runs.
     */
    void QuitWhenIdle();

    /**
     * @brief Check whether this thread owns the native loop.
     * @return True on the thread that constructed the adapter.
     */
    [[nodiscard]] bool IsOnOwningThread() const noexcept;

private:

    struct Impl;

    /**
     * @brief Native adapter resources owned by the loop.
     */
    const std::unique_ptr<Impl> impl_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_BACKEND_WINDOWS_RUN_LOOP_H
