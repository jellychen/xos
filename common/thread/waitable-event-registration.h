/**
 * @file waitable-event-registration.h
 * @brief Links a blocking or asynchronous consumer into an event's wait list.
 */

#ifndef COMMON_THREAD_WAITABLE_EVENT_REGISTRATION_H
#define COMMON_THREAD_WAITABLE_EVENT_REGISTRATION_H

#include <cstddef>

namespace XOS::Common {

class WaitableEvent;

namespace Detail {

/**
 * @brief Intrusive entry retained by a wait or watch.
 * @details The event mutex protects the list. Delivery returns true if the consumer accepted
 *          the signal. It runs under that mutex and may schedule user work for later execution.
 */
struct WaitableEventRegistration {
    // Optional source event for grouped waits, delivery context, and original input index.

    /**
     * @brief Borrowed event whose wait list contains this registration.
     */
    WaitableEvent* event_ = nullptr;

    /**
     * @brief Borrowed state passed to the notification callback.
     */
    void* context_ = nullptr;

    /**
     * @brief Position of this event in the caller's input set.
     */
    std::size_t index_ = 0;

    /**
     * @brief Attempt delivery to this entry's consumer.
     */
    bool (*deliver_)(void*, std::size_t) = nullptr;

    // Neighboring entries accessed only under the owner event's mutex.

    /**
     * @brief Previous registration in the event's intrusive wait list.
     */
    WaitableEventRegistration* previous_ = nullptr;

    /**
     * @brief Next registration in the event's intrusive wait list.
     */
    WaitableEventRegistration* next_ = nullptr;
};

}  // namespace Detail
}  // namespace XOS::Common

#endif  // COMMON_THREAD_WAITABLE_EVENT_REGISTRATION_H
