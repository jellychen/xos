/**
 * @file system-event-worker.h
 * @brief Dispatches desktop integration events on a serial worker.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_EVENT_WORKER_H
#define NXR_PLATFORM_BACKEND_SYSTEM_EVENT_WORKER_H

#include "callback-context.h"

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace XOS::Platform::Internal {

/**
 * @brief Queues native events without executing application code on an operating-system thread.
 */
template <class Event>
class SystemEventWorker final : public std::enable_shared_from_this<SystemEventWorker<Event>> {
public:

    /**
     * @brief Stores the callback before starting the worker.
     * @param callback Application callback.
     */
    explicit SystemEventWorker(std::function<void(const Event&)> callback)
        : callback_(std::make_unique<std::function<void(const Event&)>>(std::move(callback))) {
    }

    /**
     * @brief Starts delivery after registration succeeds.
     */
    void Start() {
        std::thread([worker = this->shared_from_this()] { worker->Run(); }).detach();
    }

    /**
     * @brief Queues an event received by an operating-system callback.
     * @param event Interaction to deliver unless the pending queue has reached its limit.
     */
    void Send(Event event) noexcept {
        try {
            std::lock_guard lock(mutex_);
            if (!stopped_ && events_.size() < capacity_) {
                const bool needsWake = events_.empty();
                events_.push_back(std::move(event));
                if (needsWake) {
                    ready_.notify_one();
                }
            }
        } catch (...) {
            // An allocation failure must not escape into a native callback.
        }
    }

    /**
     * @brief Stops delivery and releases the native registration exactly once.
     * @param registration Native token stored by the associated client handle.
     * @details Callbacks defer cleanup to the worker to avoid waiting on another callback.
     */
    void Stop(std::shared_ptr<void>& registration) noexcept {
        std::unique_lock lock(mutex_);
        stopped_ = true;
        events_.clear();
        ready_.notify_all();
        if (CallbackContext::Active()) {
            if (registration) {
                pending_registration_ = std::move(registration);
            }
            return;
        }
        ready_.wait(lock, [&] { return !active_ && !cleaning_up_; });
        if (registration) {
            pending_registration_ = std::move(registration);
        }
        ReleaseResources(lock);
    }

private:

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
            ready_.wait(lock, [&] { return stopped_ || !events_.empty(); });
            if (stopped_) {
                ReleaseResources(lock);
                return;
            }
            auto event = std::move(events_.front());
            events_.pop_front();
            active_ = true;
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
    std::shared_ptr<void>                              pending_registration_;
    std::mutex                                         mutex_;
    std::condition_variable                            ready_;
    std::deque<Event>                                  events_;
    bool                                               stopped_     = false;
    bool                                               active_      = false;
    bool                                               cleaning_up_ = false;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_EVENT_WORKER_H
