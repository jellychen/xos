/**
 * @file typed-listener.h
 * @brief Stores a subscriber's concrete callable in its registration allocation.
 */

#ifndef XOS_SUBSCRIBER_TYPED_LISTENER_H
#define XOS_SUBSCRIBER_TYPED_LISTENER_H

#include "listener.h"

#include <functional>
#include <utility>

namespace XOS::Subscriber::Detail {

/**
 * @brief Holds the callable alongside the registration metadata.
 * @tparam Event Complete event type accepted by the callable.
 * @tparam Callback Concrete callable stored by value.
 * @details Allocate through shared_ptr<TypedListener> so destruction uses the complete type.
 */
template <class Event, class Callback>
struct TypedListener final : Listener {
    /**
     * @brief Initialize the callback and its erased dispatcher.
     * @tparam Target Value category used to initialize the callable.
     * @param state Registry owning this registration.
     * @param target Callback to copy or move into the listener.
     * @throws Any exception from constructing the stored callable.
     */
    template <class Target>
    TypedListener(const std::shared_ptr<BusState>& state, Target&& target)
        : Listener{typeid(Event), state, &Invoke}, callback_(std::forward<Target>(target)) {
    }

    /**
     * @brief Forward the original event to the concrete callable.
     * @param listener Base of a pinned listener created by this specialization.
     * @param event Borrowed address of an Event.
     * @throws Any exception from invoking the callback.
     */
    static void Invoke(Listener& listener, const void* event) {
        std::invoke(
            static_cast<TypedListener&>(listener).callback_, *static_cast<const Event*>(event));
    }

    /**
     * @brief Owned callable, which may contain move-only captures.
     */
    Callback callback_;
};

}  // namespace XOS::Subscriber::Detail

#endif  // XOS_SUBSCRIBER_TYPED_LISTENER_H
