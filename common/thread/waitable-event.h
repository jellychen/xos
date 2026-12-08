/**
 * @file waitable-event.h
 * @brief Signals waiting threads with manual or automatic reset semantics.
 */

#ifndef COMMON_THREAD_WAITABLE_EVENT_H
#define COMMON_THREAD_WAITABLE_EVENT_H

#include "../time/deadline.h"

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <span>

namespace XOS::Common {

namespace Detail {
struct WaitableEventLifetime;
struct WaitableEventRegistration;
class WaitableEventWatch;
class WaitableEventTestPeer;
}  // namespace Detail

/**
 * @brief A binary synchronization event with optional timed waits.
 * @details A signal persists if no waiter consumes it. Multiple signals can coalesce.
 *          Reset clears a stored signal. A signal already delivered to a waiter stays delivered.
 *          All direct calls and blocking waits must finish before destruction. An asynchronous
 *          WaitableEventWatcher can outlive the event.
 */
class WaitableEvent final {
public:

    /**
     * @brief Selects how a successful wait consumes a signal.
     */
    enum class ResetMode {
        /**
         * @brief Release all waiters and remain signaled until Reset().
         */
        MANUAL,

        /**
         * @brief Allow exactly one successful wait to consume each pending signal.
         */
        AUTOMATIC,
    };

    /**
     * @brief Initialize the event's signaling policy and state.
     * @param mode Manual or automatic reset.
     * @param signaled Whether the event starts with a pending signal.
     */
    explicit WaitableEvent(ResetMode mode, bool signaled = false);

    /**
     * @brief End the event lifetime while allowing outstanding asynchronous watch handles to stop.
     */
    ~WaitableEvent();

    /**
     * @brief Set the signal and wake the relevant waiting threads.
     */
    void Signal();

    /**
     * @brief Clear any pending signal.
     */
    void Reset();

    /**
     * @brief Observe a stored signal and consume it in automatic mode.
     * @return True when this probe acquired the signal.
     */
    [[nodiscard]] bool IsSignaled() const;

    /**
     * @brief Wait for a signal and consume it in automatic mode.
     */
    void Wait();

    /**
     * @brief Wait until signaled or the monotonic deadline expires.
     * @param deadline Absolute steady-clock limit.
     * @return True when the event was observed signaled and a wait succeeded.
     */
    [[nodiscard]] bool WaitUntil(Deadline deadline);

    /**
     * @brief Wait for one of several events and acquire only the selected signal.
     * @param events Nonempty range of non-null events, borrowed for the duration of the wait.
     * @return Original index of the selected event.
     * @details Chooses the lowest index among signals already pending when checking the events.
     *          Otherwise the first event to deliver a signal wins. Repeated event pointers use
     *          their first index.
     */
    [[nodiscard]] static std::size_t WaitMany(std::span<WaitableEvent* const> events);

    /**
     * @brief Acquire one event's signal or wait until the monotonic deadline.
     * @param events Nonempty range of non-null events, borrowed for the duration of the wait.
     * @param deadline Absolute steady-clock limit.
     * @return Original index of the selected event, or no value if this wait timed out.
     * @details A pending signal can be acquired even at an expired deadline. Selection and
     *          duplicate handling follow WaitMany().
     */
    [[nodiscard]] static std::optional<std::size_t> WaitManyUntil(
        std::span<WaitableEvent* const> events,
        Deadline                        deadline);

private:

    friend class Detail::WaitableEventTestPeer;
    friend class Detail::WaitableEventWatch;

    /**
     * @brief Acquire a stored signal while holding mutex_.
     * @return True when a signal was available.
     */
    [[nodiscard]] bool TakeSignalLocked() const noexcept;

    /**
     * @brief Register a blocking or asynchronous waiter while holding mutex_.
     * @param registration Node owned by the wait or watch operation.
     */
    void EnqueueLocked(Detail::WaitableEventRegistration& registration) noexcept;

    /**
     * @brief Unlink a registration while holding mutex_, if it is still queued.
     * @param registration Node owned by the waiting call.
     */
    void RemoveLocked(Detail::WaitableEventRegistration& registration) noexcept;

    /**
     * @brief Acquire a signal or register a single waiter.
     * @param deadline Optional steady-clock limit.
     * @return True if this wait acquired the signal.
     */
    [[nodiscard]] bool WaitImpl(std::optional<Deadline> deadline);

    /**
     * @brief Acquire an existing signal or register one waiter with several events.
     * @param events Nonempty range of non-null events.
     * @param deadline Optional steady-clock limit.
     * @return Original index of the selected event, or no value on timeout.
     */
    [[nodiscard]] static std::optional<std::size_t> WaitManyImpl(
        std::span<WaitableEvent* const> events,
        std::optional<Deadline>         deadline);

    /**
     * @brief Whether the signal remains set after a successful wait.
     */
    const ResetMode mode_;

    // The mutex guards the stored signal and the FIFO list of borrowed waiter registrations.

    /**
     * @brief Guards signal state and the intrusive list of pending waiters.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Whether a signal is available to satisfy a waiter.
     */
    mutable bool signaled_;

    /**
     * @brief Oldest registration in the pending wait list, or null when empty.
     */
    Detail::WaitableEventRegistration* first_waiter_ = nullptr;

    /**
     * @brief Newest registration in the pending wait list, or null when empty.
     */
    Detail::WaitableEventRegistration* last_waiter_ = nullptr;

    /**
     * @brief Lazily allocated lifetime token shared only with asynchronous watches.
     * @details First assignment requires mutex_. The token then guards access during teardown.
     */
    std::shared_ptr<Detail::WaitableEventLifetime> watch_lifetime_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_WAITABLE_EVENT_H
