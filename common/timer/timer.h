/**
 * @file timer.h
 * @brief Declares a millisecond timer queue driven by explicit ticks.
 */

#ifndef COMMON_TIMER_TIMER_H
#define COMMON_TIMER_TIMER_H

#include "timer-handle.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Common {

class EventLooper;

/**
 * @brief Owns timeouts and intervals for a caller-driven event loop.
 * @details Calls may overlap across threads while the instance is alive. A single Tick dispatches
 *          callbacks at a time, on its calling thread. Callbacks may schedule, cancel, query, or
 *          destroy this queue. External callers must coordinate the lifetime of the Timer object.
 */
class Timer final {
public:

    /**
     * @brief Selects the data structure used to track pending deadlines.
     */
    enum class Backend {
        /**
         * @brief Indexed binary min-heap, with logarithmic insertion and removal.
         */
        HEAP,
        /**
         * @brief Hierarchical timing wheel with one-millisecond base slots.
         */
        WHEEL,
    };

    /**
     * @brief Special values returned by NextDelay.
     */
    enum : std::uint64_t {
        /**
         * @brief No pending deadline, so the event loop can wait indefinitely.
         */
        NO_WAKEUP = std::numeric_limits<std::uint64_t>::max(),
    };

    /**
     * @brief Opaque identity for exactly one registration. The default handle is empty.
     */
    using Handle = TimerHandle;

    /**
     * @brief Callable owned by a timer until it fires once or is canceled.
     */
    using Callback = std::function<void()>;

    /**
     * @brief Optional clock returning nondecreasing millisecond timestamps without calling Timer.
     */
    using Clock = std::uint64_t (*)() noexcept;

    /**
     * @brief Create an empty timer queue.
     * @param backend Data structure used to track deadlines.
     * @param clock Clock function, or null to use the system monotonic clock.
     * @throws std::bad_alloc If the queue cannot be allocated.
     */
    explicit Timer(Backend backend = Backend::HEAP, Clock clock = nullptr);

    /**
     * @brief Find the automatic timer queue registered by the current thread's EventLooper.
     * @return Borrowed queue until its owning looper is destroyed, or null without a looper.
     * @details The looper drives Tick() at each deadline. Call SetTimeout(), SetInterval()
     *          and Cancel() from its owning thread, or post changes through its task runner.
     */
    [[nodiscard]] static Timer* Current() noexcept;

    /**
     * @brief Stop dispatch and release pending callbacks.
     * @details When destroyed from a callback, the in-flight tick retains the scheduler until it
     * exits.
     */
    ~Timer();

    /**
     * @brief Prevent copying an owning queue.
     * @param other Timer queue that would otherwise be copied.
     */
    Timer(const Timer& other) = delete;

    /**
     * @brief Prevent replacing an owning queue by copying.
     * @param other Timer queue that would otherwise be copied.
     * @return This queue.
     */
    Timer& operator=(const Timer& other) = delete;

    /**
     * @brief Schedule a callback to run once.
     * @param callback Callable to own and invoke.
     * @param delayMs Delay in milliseconds, clamped to zero for negative values.
     * @return Nonempty handle on success, or an empty handle for invalid input or exhaustion.
     * @throws Any exception raised while storing or registering the callable.
     */
    [[nodiscard]] Handle SetTimeout(Callback&& callback, std::int64_t delayMs = 0);

    /**
     * @brief Schedule a one-shot callable, including one with move-only captures.
     * @tparam Callable Invocable type that can be owned by the queue.
     * @param callback Callable copied from an lvalue or moved from an rvalue.
     * @param delayMs Delay in milliseconds, clamped to zero for negative values.
     * @return Registration handle, or an empty handle for invalid input or exhaustion.
     * @throws Any exception raised while storing or registering the callable.
     */
    template <class Callable>
        requires(
            std::is_constructible_v<std::decay_t<Callable>, Callable> &&
            std::is_invocable_v<std::decay_t<Callable>&>)
    [[nodiscard]] Handle SetTimeout(Callable&& callback, std::int64_t delayMs = 0) {
        const auto state = state_;
        return state ? Schedule(
                           state, PrepareCallback(std::forward<Callable>(callback)), delayMs, false)
                     : Handle{};
    }

    /**
     * @brief Schedule a repeating callback.
     * @param callback Callable to own and invoke.
     * @param intervalMs Period in milliseconds, clamped to at least one.
     * @return Nonempty handle on success, or an empty handle for invalid input or exhaustion.
     * @throws Any exception raised while storing or registering the callable.
     */
    [[nodiscard]] Handle SetInterval(Callback&& callback, std::int64_t intervalMs);

    /**
     * @brief Schedule a repeating callable, including one with move-only captures.
     * @tparam Callable Invocable type that can be owned by the queue.
     * @param callback Callable copied from an lvalue or moved from an rvalue.
     * @param intervalMs Period in milliseconds, clamped to at least one.
     * @return Registration handle, or an empty handle for invalid input or exhaustion.
     * @throws Any exception raised while storing or registering the callable.
     */
    template <class Callable>
        requires(
            std::is_constructible_v<std::decay_t<Callable>, Callable> &&
            std::is_invocable_v<std::decay_t<Callable>&>)
    [[nodiscard]] Handle SetInterval(Callable&& callback, std::int64_t intervalMs) {
        const auto state = state_;
        return state
                   ? Schedule(
                         state, PrepareCallback(std::forward<Callable>(callback)), intervalMs, true)
                   : Handle{};
    }

    /**
     * @brief Cancel a timeout or interval, including an interval from its own callback.
     * @param handle Registration to cancel.
     * @return True if the registration was active. An invocation already claimed may finish.
     */
    bool Cancel(Handle handle) noexcept;

    /**
     * @brief Check whether a registration is active in this queue.
     * @param handle Registration to check.
     * @return True if active. One-shot handles expire before their callbacks start.
     */
    [[nodiscard]] bool IsValid(Handle handle) const noexcept;

    /**
     * @brief Count active registrations, including intervals whose callbacks are running.
     * @return Number of active timers.
     */
    [[nodiscard]] std::size_t Size() const noexcept;

    /**
     * @brief Query the millisecond delay until the earliest pending callback.
     * @return Zero if a timer is due, a positive delay otherwise, or NO_WAKEUP if none is pending.
     * @details Takes a snapshot without invoking callbacks. A running interval has no pending
     *          deadline until it rearms. The wheel may scan a bucket to repair its cached
     *          minimum after a removal. If another thread can change the queue while the event
     *          loop waits, use the event loop's own wakeup mechanism to refresh the delay.
     */
    [[nodiscard]] std::uint64_t NextDelay() const noexcept;

    /**
     * @brief Run eligible callbacks up to the work limit on the calling thread.
     * @param workLimit Maximum number of callbacks and queue maintenance steps combined.
     * @return Number of callbacks invoked. Zero can also mean the budget went to maintenance.
     * @details Nested and overlapping ticks return zero. Registrations made during a callback
     *          first become eligible on a later outer tick. Equal deadlines run in queue insertion
     *          order, including interval rearms. Intervals skip missed periods and repeat relative
     *          to the tick that invoked them. Work left after the limit remains queued.
     * @throws Any exception from a callback. Other timers remain queued for later ticks.
     */
    std::size_t Tick(std::size_t workLimit = 256);

private:

    friend class EventLooper;

    /**
     * @brief Install the owner that publishes the nearest deadline to the task queue.
     * @param context Looper state that lives at least as long as the installed timer.
     * @param notify Nonblocking deadline update receiving a delay or NO_WAKEUP.
     * @param accepting Returns whether the looper can accept and dispatch timer work.
     * @pre Bind once before sharing the timer.
     */
    void BindWake(
        void* context,
        void (*notify)(void*, std::uint64_t) noexcept,
        bool (*accepting)(void*) noexcept) noexcept;

    /**
     * @brief Stop the attached timer from accepting or dispatching callbacks.
     */
    void Close() noexcept;

    /**
     * @brief Active looper timer borrowed by the calling thread.
     */
    inline static thread_local Timer* current_ = nullptr;

    /**
     * @brief Own a callable so moving it inside the scheduler cannot run user lifecycle hooks.
     * @tparam Callable Original callable type.
     * @param callback Callable to copy or move outside the scheduler lock.
     * @return A prepared callback, empty for a null function pointer or empty Callback.
     * @throws Any exception raised while constructing the owned callable.
     */
    template <class Callable>
    [[nodiscard]] static Callback PrepareCallback(Callable&& callback) {
        using Target = std::decay_t<Callable>;
        if constexpr (
            std::is_trivially_copy_constructible_v<Target> &&
            std::is_trivially_move_constructible_v<Target> &&
            std::is_trivially_destructible_v<Target>) {
            return Callback(std::forward<Callable>(callback));
        } else {
            if constexpr (std::is_same_v<Target, Callback>) {
                if (!callback) {
                    return {};
                }
            }
            // Some standard libraries copy a small target when moving a std::function.
            // For nontrivial targets, those operations must only touch the owning pointer.
            auto target = std::make_shared<Target>(std::forward<Callable>(callback));
            return [target = std::move(target)] { std::invoke(*target); };
        }
    }

    /**
     * @brief Register a prepared callback with an already retained scheduler.
     * @param state Scheduler retained even if callback construction destroyed its Timer.
     * @param callback Prepared callback to move into the queue.
     * @param delayMs Requested interval or delay, in milliseconds.
     * @param repeating True for an interval and false for a one-shot.
     * @return Handle of the new registration, or an empty handle if it cannot be accepted.
     * @throws std::bad_alloc If registration storage cannot grow.
     */
    [[nodiscard]] static Handle Schedule(
        const std::shared_ptr<Detail::TimerState>& state,
        Callback&&                                 callback,
        std::int64_t                               delayMs,
        bool                                       repeating);

    /**
     * @brief Owns scheduler state, which an in-progress tick can keep alive during destruction.
     */
    std::shared_ptr<Detail::TimerState> state_;
};

}  // namespace XOS::Common

#endif  // COMMON_TIMER_TIMER_H
