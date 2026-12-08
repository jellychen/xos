/**
 * @file system-event-worker.h
 * @brief Dispatches desktop integration events on a serial worker.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_EVENT_WORKER_H
#define NXR_PLATFORM_BACKEND_SYSTEM_EVENT_WORKER_H

#include "callback-context.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>

namespace XOS::Platform::Internal {

/**
 * @brief Queues native events without executing application code on an operating-system thread.
 */
template <class Event>
class SystemEventWorker final : public std::enable_shared_from_this<SystemEventWorker<Event>> {
    // Reserved delivery markers must be usable even when queue allocation fails.
    static_assert(
        std::is_nothrow_copy_constructible_v<Event> && std::is_nothrow_move_constructible_v<Event>);

public:

    /**
     * @brief Stores the callback before starting the worker.
     * @param callback Application callback.
     * @param overflowEvent Optional marker delivered after the last event accepted before a gap.
     */
    explicit SystemEventWorker(
        std::function<void(const Event&)> callback,
        std::optional<Event>              overflowEvent = std::nullopt)
        : callback_(std::make_unique<std::function<void(const Event&)>>(std::move(callback))),
          overflow_event_(std::move(overflowEvent)) {
    }

    /**
     * @brief Starts delivery after registration succeeds.
     */
    void Start() {
        std::thread([worker = this->shared_from_this()] { worker->Run(); }).detach();
    }

    /**
     * @brief Queues an event received by an operating-system callback.
     * @param event Interaction to deliver unless the worker cannot accept more events.
     */
    void Send(Event event) noexcept {
        std::lock_guard lock(mutex_);
        if (stopped_ || ended_ || overflow_pending_) {
            return;
        }
        if (events_.size() < capacity_) {
            const bool needsWake = events_.empty();
            try {
                events_.push_back(std::move(event));
                if (needsWake) {
                    ready_.notify_one();
                }
                return;
            } catch (...) {
                // Use the reserved marker when the native callback cannot allocate queue storage.
            }
        }
        QueueDiscontinuity();
    }

    /**
     * @brief Records a native delivery gap while the existing registration remains usable.
     */
    void MarkDiscontinuity() noexcept {
        std::lock_guard lock(mutex_);
        if (!stopped_ && !ended_ && !overflow_pending_) {
            QueueDiscontinuity();
        }
    }

    /**
     * @brief Queues a final native-source notification outside the bounded event queue.
     * @param event Terminal notification to deliver after any accepted events and overflow marker.
     */
    void End(Event event) noexcept {
        std::lock_guard lock(mutex_);
        if (stopped_ || ended_) {
            return;
        }
        ended_ = true;
        terminal_event_.emplace(std::move(event));
        ready_.notify_one();
    }

    /**
     * @brief Stops delivery and releases the native registration exactly once.
     * @param registration Native token stored by the associated client handle.
     * @details Callbacks defer cleanup to the worker to avoid waiting on another callback.
     */
    void Stop(std::shared_ptr<void>& registration) noexcept {
        (void)StopAndWait(registration, std::chrono::milliseconds::max());
    }

    /**
     * @brief Stops delivery and optionally waits for release of the native token and callback.
     * @param registration Native token stored by the associated client handle.
     * @param timeout Maximum wait. Nonpositive values request shutdown and check progress.
     * @return True once the native token and callback captures have been released.
     */
    bool StopAndWait(
        std::shared_ptr<void>&    registration,
        std::chrono::milliseconds timeout) noexcept {
        using Clock       = std::chrono::steady_clock;
        const auto now    = Clock::now();
        const auto latest = Clock::time_point::max();
        const auto room   = std::chrono::duration_cast<std::chrono::milliseconds>(
            latest - std::max(now, Clock::time_point{}));
        std::unique_lock lock(mutex_);
        if (!stopped_) {
            stopped_              = true;
            overflow_pending_     = false;
            pending_registration_ = std::move(registration);
            events_.clear();
            terminal_event_.reset();
            ready_.notify_all();
        }
        const auto drained = [&] { return !pending_registration_ && !callback_ && !cleaning_up_; };
        if (CallbackContext::Active() || timeout <= std::chrono::milliseconds::zero()) {
            return drained();
        }
        if (timeout > room) {
            // Traditional cancellation may release an idle registration on the calling thread.
            ready_.wait(lock, [&] { return !active_ && !cleaning_up_; });
            ReleaseResources(lock);
            return true;
        }
        // A finite caller never runs a native destructor that could outlast its deadline.
        return ready_.wait_until(lock, now + timeout, drained);
    }

private:

    /**
     * @brief Reserves one marker for a contiguous gap and wakes the worker when supported.
     * @pre The caller holds the worker lock.
     */
    void QueueDiscontinuity() noexcept {
        if (overflow_event_) {
            // The gap ends when the worker consumes the marker, preserving accepted event order.
            overflow_pending_ = true;
            ready_.notify_one();
        }
    }

    /**
     * @brief Takes the next queued event, discontinuity marker or terminal notification in order.
     * @return Event to deliver while the worker lock is released.
     * @pre The caller holds the worker lock and at least one event or marker is pending.
     */
    Event TakeEvent() noexcept {
        if (!events_.empty()) {
            auto event = std::move(events_.front());
            events_.pop_front();
            return event;
        }
        if (std::exchange(overflow_pending_, false)) {
            return *overflow_event_;
        }
        auto event = std::move(*terminal_event_);
        terminal_event_.reset();
        return event;
    }

    /**
     * @brief Releases native registration and callback ownership without holding the worker lock.
     * @param lock The held worker lock, returned in the same state.
     */
    void ReleaseResources(std::unique_lock<std::mutex>& lock) noexcept {
        if (!pending_registration_ && !callback_) {
            return;
        }
        auto native   = std::move(pending_registration_);
        auto callback = std::move(callback_);
        cleaning_up_  = true;
        lock.unlock();
        {
            const CallbackContext context;
            native.reset();
            callback.reset();
        }
        lock.lock();
        cleaning_up_ = false;
        ready_.notify_all();
    }

    /**
     * @brief Runs queued callbacks in order until cancellation.
     */
    void Run() {
        std::unique_lock lock(mutex_);
        for (;;) {
            ready_.wait(lock, [&] {
                return stopped_ || !events_.empty() || overflow_pending_ || terminal_event_;
            });
            if (stopped_) {
                ReleaseResources(lock);
                return;
            }
            const auto event = TakeEvent();
            active_          = true;
            lock.unlock();
            try {
                const CallbackContext context;
                (*callback_)(event);
            } catch (...) {
                // Keep the native registration usable after an application exception.
            }
            lock.lock();
            active_ = false;
            if (stopped_) {
                ready_.notify_all();
            }
        }
    }

    /**
     * @brief Maximum number of events held while an application callback is busy.
     */
    static constexpr std::size_t capacity_ = 256;

    // The mutex guards the queue, callback and native release state.
    std::unique_ptr<std::function<void(const Event&)>> callback_;
    const std::optional<Event>                         overflow_event_;
    std::optional<Event>                               terminal_event_;
    std::shared_ptr<void>                              pending_registration_;
    std::mutex                                         mutex_;
    std::condition_variable                            ready_;
    std::deque<Event>                                  events_;
    bool                                               overflow_pending_ = false;
    bool                                               ended_            = false;
    bool                                               stopped_          = false;
    bool                                               active_           = false;
    bool                                               cleaning_up_      = false;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_EVENT_WORKER_H
