/**
 * @file waitable-event-lifetime.h
 * @brief Synchronizes asynchronous watch removal with event destruction.
 */

#ifndef COMMON_THREAD_WAITABLE_EVENT_LIFETIME_H
#define COMMON_THREAD_WAITABLE_EVENT_LIFETIME_H

#include <mutex>

namespace XOS::Common {

class WaitableEvent;

namespace Detail {

/**
 * @brief Gives watchers access to a live event without keeping the event object alive.
 * @details A watcher locks this token before accessing the event for removal. If the event
 *          has already invalidated the token, the watcher no longer needs to unlink its node.
 */
struct WaitableEventLifetime {
    /**
     * @brief Link a freshly allocated token to its live event.
     * @param event Event whose destructor will clear the reference.
     */
    explicit WaitableEventLifetime(WaitableEvent& event) noexcept : event_(&event) {
    }

    // Acquire the lifetime lock before the event mutex when both are needed.

    /**
     * @brief Serializes event access by watchers with detachment in the event destructor.
     */
    std::mutex mutex_;

    /**
     * @brief Borrowed event pointer cleared under the mutex before the event is destroyed.
     */
    WaitableEvent* event_;
};

}  // namespace Detail
}  // namespace XOS::Common

#endif  // COMMON_THREAD_WAITABLE_EVENT_LIFETIME_H
