/**
 * @file io-run-loop.h
 * @brief Dispatches bounded tasks and native POSIX descriptor readiness on one thread.
 */

#ifndef COMMON_THREAD_BACKEND_POSIX_IO_RUN_LOOP_H
#define COMMON_THREAD_BACKEND_POSIX_IO_RUN_LOOP_H

#include "../../sequenced-task-runner.h"
#include "../../../types/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <system_error>

namespace XOS::Common {

namespace Detail {
class HarmonyHostEventLooper;
class PollHostEventLooper;
}

/**
 * @brief Drives scheduled tasks and level-triggered native descriptor watches.
 * @details Construct, run, register watches and destroy on one thread. Other threads may
 *          post tasks and request shutdown. Join them before destroying the loop.
 */
class PosixIoRunLoop final {
public:

    /**
     * @brief Controls how many callbacks a registration can dispatch.
     */
    enum class WatchMode {
        /**
         * @brief Keep the registration until cancellation or shutdown.
         */
        PERSISTENT,
        /**
         * @brief Remove the registration before delivering its first event.
         */
        ONCE,
    };

    /**
     * @brief Readiness of interest to a descriptor callback.
     */
    enum class Interest {
        /**
         * @brief Readable data or end of stream.
         */
        READ,
        /**
         * @brief Available space for writing.
         */
        WRITE,
        /**
         * @brief Either readable or writable.
         */
        READ_WRITE,
    };

    /**
     * @brief Readiness and terminal conditions returned by the OS.
     */
    struct Events {
        /**
         * @brief Data can be read, or a read may report end of stream.
         */
        bool readable_;
        /**
         * @brief Writing may make progress.
         */
        bool writable_;
        /**
         * @brief The OS reported peer disconnect or write shutdown.
         */
        bool hangup_;
        /**
         * @brief The kernel reported an error condition.
         */
        bool error_;
    };

    /**
     * @brief Identifier unique to a successful registration within this loop.
     */
    using WatchId = std::uint64_t;

    /**
     * @brief Receives a borrowed descriptor, valid only during the callback, and readiness flags.
     * @details Do not close the borrowed descriptor. Watch sockets and pipes in nonblocking
     *          mode. Call Unwatch() or make progress when a condition remains ready.
     */
    using WatchCallback = std::function<void(int, Events)>;

    /**
     * @brief Work transferred once to the owning thread.
     */
    using Task = TaskQueue::Task;

    /**
     * @brief Construct an empty loop for the current thread.
     * @param taskCapacity Positive maximum number of pending tasks.
     * @param watchCapacity Positive maximum number of registered watches.
     * @throws std::invalid_argument If either capacity is invalid.
     * @throws std::length_error If polling storage cannot represent the capacity.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::system_error If the native event source cannot be created.
     */
    PosixIoRunLoop(std::size_t taskCapacity, std::size_t watchCapacity);

    /**
     * @brief Discard remaining work and release native descriptors.
     * @pre Call on the owning thread outside Run() after other threads have stopped using it.
     */
    ~PosixIoRunLoop();

    /**
     * @brief Borrow the I/O queue as an owner-thread sequence for cross-thread task posting.
     * @return Handle that interrupts native waiting on accepted posts and rejects posts on close.
     * @details The handle does not retain the adapter or its native descriptors.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Register a descriptor to be polled until Unwatch() or shutdown.
     * @param descriptor Open POSIX descriptor kept valid by the caller for this call.
     * @param interest Readiness to request.
     * @param callback Callable moved only on successful registration.
     * @return Watch ID or a system error. The loop owns a close-on-exec duplicate of the
     *         descriptor and the caller retains ownership of the original.
     * @throws std::bad_alloc If watch storage cannot be allocated.
     * @pre Call on the owning thread. A callback can change watches during dispatch.
     */
    [[nodiscard]] Result<WatchId, std::error_code>
    Watch(int descriptor, Interest interest, WatchCallback&& callback);

    /**
     * @brief Register persistent or one-shot descriptor readiness.
     * @param descriptor Open descriptor valid throughout this call.
     * @param interest Readiness to request.
     * @param mode Lifetime of the registration. A one-shot watch releases its slot before
     *             the callback, while keeping the borrowed descriptor valid for that call.
     * @param callback Callable moved only on successful registration.
     * @return Watch ID for the new registration or a system error.
     * @throws std::bad_alloc If watch storage cannot be allocated.
     * @pre Call on the owning thread.
     */
    [[nodiscard]] Result<WatchId, std::error_code>
    Watch(int descriptor, Interest interest, WatchMode mode, WatchCallback&& callback);

    /**
     * @brief Remove a watch and close its duplicate when any active callback returns.
     * @param id Watch ID returned by this loop.
     * @return True if the registration was removed.
     * @pre Call on the owning thread. The callback may remove itself.
     */
    bool Unwatch(WatchId id);

    /**
     * @brief Post ready work and wake the loop from any thread.
     * @param task Work moved on acceptance and retained on rejection.
     * @return True if accepted.
     * @throws std::bad_alloc If task storage cannot be allocated.
     */
    [[nodiscard]] bool TryPost(Task&& task);

    /**
     * @brief Schedule work and wake the loop from any thread.
     * @param task Work moved on acceptance and retained on rejection.
     * @param due Earliest monotonic time at which work may run.
     * @return True if accepted.
     * @throws std::bad_alloc If task storage cannot be allocated.
     */
    [[nodiscard]] bool TryPostAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Post ready work and obtain a cancellation ticket from any thread.
     * @param task Work moved on acceptance and retained on rejection.
     * @return Ticket or an empty value on rejection.
     * @throws std::bad_alloc If task storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelable(Task&& task);

    /**
     * @brief Schedule cancellable work from any thread.
     * @param task Work moved on acceptance and retained on rejection.
     * @param due Earliest monotonic time at which work may run.
     * @return Ticket or an empty value on rejection.
     * @throws std::bad_alloc If task storage cannot be allocated.
     */
    [[nodiscard]] TaskTicket TryPostCancelableAt(Task&& task, Deadline::TimePoint due);

    /**
     * @brief Dispatch tasks and watches until Quit() is requested, then release the watches.
     * @pre Call on the owning thread outside an active Run().
     * @throws std::system_error If the native wait fails.
     * @throws Any exception raised by a task or watch. Run() can be called again afterward.
     */
    void Run();

    /**
     * @brief Request permanent shutdown and discard unclaimed tasks.
     * @details Safe from any thread. The active callback can finish. Pending task captures
     *          are destroyed on the caller's thread, outside the queue lock.
     */
    void Quit();

    /**
     * @brief Check whether the current thread owns the loop.
     * @return True on the thread on which the loop was constructed.
     */
    [[nodiscard]] bool IsOnOwningThread() const noexcept;

private:

    friend class Detail::HarmonyHostEventLooper;
    friend class Detail::PollHostEventLooper;

    /**
     * @brief Borrow the native epoll descriptor for outer toolkit integration.
     * @return Descriptor valid for the lifetime of this loop.
     */
    [[nodiscard]] int GetNativeDescriptor() const noexcept;

    /**
     * @brief Find the earliest deadline for an armed host timer.
     * @return Earliest task or timer deadline, if any.
     */
    [[nodiscard]] std::optional<Deadline::TimePoint> NextDeadline() const noexcept;

    /**
     * @brief Drain native signals then dispatch a nonblocking batch.
     * @return True if a task or Common timer callback ran.
     */
    bool DispatchNativeBatch();

    struct Impl;

    /**
     * @brief Owned queue and native resources shared with task producers.
     */
    const std::unique_ptr<Impl> impl_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_BACKEND_POSIX_IO_RUN_LOOP_H
