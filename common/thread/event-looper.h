/**
 * @file event-looper.h
 * @brief Drives or attaches to a native event loop on the current thread.
 */

#ifndef COMMON_THREAD_EVENT_LOOPER_H
#define COMMON_THREAD_EVENT_LOOPER_H

#include "sequenced-task-runner.h"
#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <system_error>

namespace XOS::Common {

namespace Detail {
class EventLooperBackend;
class HarmonyHostEventLooper;
}

/**
 * @brief Owns a native event loop adapter and its bounded Common task queue.
 * @details Create, drive and destroy on the same thread. Producers may use the task runner
 *          from other threads and may call Quit() while the EventLooper is alive.
 *          Only one EventLooper may be registered per thread.
 *          A due timer yields a bounded number of turns to earlier tasks, including tasks
 *          submitted with deadlines already in the past.
 */
class EventLooper final {
public:

    /**
     * @brief Select who drives the native loop.
     */
    enum class Mode {
        /**
         * @brief Run() drives the native loop on the creating thread.
         */
        OWNED,
        /**
         * @brief An existing GUI loop delivers Common work.
         */
        HOST,
        /**
         * @brief Wait for tasks and timer deadlines on a dedicated thread.
         */
        TASKS,
    };

    /**
     * @brief Native descriptor conditions, delivered together in one callback.
     */
    struct DescriptorEvents {
        /**
         * @brief Data or end of stream can be read.
         */
        bool readable_;
        /**
         * @brief A write can make progress.
         */
        bool writable_;
        /**
         * @brief The OS reported peer disconnect or write shutdown.
         */
        bool hangup_;
        /**
         * @brief The OS reported a descriptor error.
         */
        bool error_;
    };

    /**
     * @brief The descriptor conditions to monitor.
     */
    enum class DescriptorInterest {
        /**
         * @brief Notify when reading can proceed.
         */
        READ,
        /**
         * @brief Notify when writing can proceed.
         */
        WRITE,
        /**
         * @brief Notify when either operation can proceed.
         */
        READ_WRITE,
    };

    using CreateResult =
        /**
         * @brief Factory result.
         */
        Result<std::unique_ptr<EventLooper>, std::error_code>;
    /**
     * @brief Native exit code or pump failure.
     */
    using RunResult = Result<int, std::error_code>;
    /**
     * @brief Identifier scoped to one looper.
     */
    using WatchId = std::uint64_t;
    /**
     * @brief Descriptor notification.
     */
    using WatchCallback = std::function<void(int, DescriptorEvents)>;

    /**
     * @brief Check whether this build provides the requested loop mode.
     * @param mode Loop mode to check.
     * @return True if a backend is compiled in.
     */
    [[nodiscard]] static bool Supports(Mode mode = Mode::OWNED) noexcept;

    /**
     * @brief Bind a native event loop adapter to the current thread.
     * @details Android HOST requires an ALooper on this thread. OpenHarmony HOST uses
     *          CreateHarmonyEventLooper() with the host's Node-API environment.
     * @param mode Who drives dispatch. Use HOST from an existing GUI framework.
     * @param taskCapacity Positive limit for pending tasks in the submission queue.
     * @return Owned looper, an OS error, invalid_argument, device_or_resource_busy for a second
     *         looper on the thread, or operation_not_supported.
     * @throws std::bad_alloc If the queue or native adapter cannot be allocated.
     */
    [[nodiscard]] static CreateResult Create(
        Mode        mode         = Mode::OWNED,
        std::size_t taskCapacity = 128);

    /**
     * @brief Look up the looper registered on the calling thread.
     * @return Borrowed looper until its owner destroys it, or null if none is registered.
     */
    [[nodiscard]] static EventLooper* Current() noexcept;

    /**
     * @brief Obtain the current thread's submission handle.
     * @return Copyable handle, or an empty handle if the thread has no EventLooper.
     */
    [[nodiscard]] static SequencedTaskRunner CurrentTaskRunner() noexcept;

    /**
     * @brief Release native resources on the creating thread outside event dispatch.
     */
    ~EventLooper();

    /**
     * @brief Check whether the platform event pump is supplied by the host.
     * @return True when the caller can integrate this looper with a GUI pump.
     */
    [[nodiscard]] bool IsHost() const noexcept;

    /**
     * @brief Borrow a handle for immediate, delayed and cancellable work.
     * @return Task runner that safely rejects posts after shutdown.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Borrow the descriptor that Linux GUI hosts add to their native event wait.
     * @return A descriptor valid until destruction, or -1 when descriptor integration is inactive.
     * @details Use it for readiness only. Ownership remains with the EventLooper.
     */
    [[nodiscard]] int GetHostDescriptor() const noexcept;

    /**
     * @brief Drain a bounded batch when the Linux host descriptor is ready.
     * @return True if any Common tasks or timers ran.
     * @pre Call on the creating thread, outside a prepared Wayland display read.
     * @throws Any exception raised by a task, timer or native wait.
     */
    bool DispatchHostEvents();

    /**
     * @brief Run the native dispatcher until Quit() or a native stop request.
     * @return The Windows WM_QUIT exit code, zero for other successful stops, or an error.
     *          HOST mode returns operation_not_supported because the host drives dispatch.
     * @pre Call on the creating thread, outside any nested native loop.
     * @throws Exceptions raised by tasks or descriptor callbacks on the POSIX backend.
     */
    [[nodiscard]] RunResult Run();

    /**
     * @brief Stop accepting work and discard pending tasks and timers.
     * @details Wakes an owned loop. A host loop keeps running. An active callback may finish.
     */
    void Quit();

    /**
     * @brief Watch a nonblocking descriptor in an owned Linux, Android, OpenHarmony or BSD loop.
     * @param descriptor Descriptor to duplicate. The caller keeps ownership of the original.
     * @param interest Conditions that trigger dispatch.
     * @param callback Invoked on the owner with a borrowed duplicate valid during the call.
     * @param once Remove the watch before its first dispatch when true.
     * @return Watch ID or an error, including operation_not_supported on other backends.
     * @details Each looper can hold up to 128 descriptor watches.
     * @pre Call on the creating thread.
     * @throws std::bad_alloc If watch storage cannot be allocated.
     */
    [[nodiscard]] Result<WatchId, std::error_code> WatchDescriptor(
        int                descriptor,
        DescriptorInterest interest,
        WatchCallback&&    callback,
        bool               once = false);

    /**
     * @brief Stop dispatching a descriptor watch.
     * @param id An identifier issued by WatchDescriptor() for this looper.
     * @return Success, no_such_file_or_directory for an unknown ID, or operation_not_supported.
     * @pre Call on the creating thread.
     */
    [[nodiscard]] Result<void, std::error_code> UnwatchDescriptor(WatchId id);

private:

    friend class Detail::HarmonyHostEventLooper;

    struct Impl;

    /**
     * @brief Adopt a platform adapter and install the per-thread task and timer handles.
     * @param mode Dispatch ownership.
     * @param backend Constructed adapter on this thread, or null for an unsupported mode.
     * @return Owned looper or an unsupported-operation error.
     */
    [[nodiscard]] static CreateResult Adopt(
        Mode                                          mode,
        std::unique_ptr<Detail::EventLooperBackend>&& backend);

    /**
     * @brief Take ownership of the native adapter.
     * @param impl Fully constructed platform state for this thread.
     */
    explicit EventLooper(std::unique_ptr<Impl> impl) noexcept;

    /**
     * @brief Native loop state with a stable address for the life of the adapter.
     */
    const std::unique_ptr<Impl> impl_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_EVENT_LOOPER_H
