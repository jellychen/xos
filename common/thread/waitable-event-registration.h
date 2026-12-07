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
    WaitableEvent* event_   = nullptr;
    void*          context_ = nullptr;
    std::size_t    index_   = 0;

    /**
     * @brief Attempt delivery to this entry's consumer.
     */
    bool (*deliver_)(void*, std::size_t) = nullptr;

    // Neighboring entries accessed only under the owner event's mutex.
    WaitableEventRegistration* previous_ = nullptr;
    WaitableEventRegistration* next_     = nullptr;
};

}  // namespace Detail
}  // namespace XOS::Common

#endif  // COMMON_THREAD_WAITABLE_EVENT_REGISTRATION_H
