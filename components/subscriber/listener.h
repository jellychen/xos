/**
 * @file listener.h
 * @brief Defines the callback and cancellation state for a registration.
 */

#ifndef XOS_SUBSCRIBER_LISTENER_H
#define XOS_SUBSCRIBER_LISTENER_H

#include <atomic>
#include <memory>
#include <typeindex>

namespace XOS::Subscriber::Detail {

struct BusState;

/**
 * @brief Owns one callback for as long as it is registered or retained by a dispatch.
 */
struct Listener {
    /**
     * @brief Exact payload type and registry key.
     */
    const std::type_index type_;

    /**
     * @brief Registry responsible for this listener, which can close while the listener is pinned.
     */
    const std::weak_ptr<BusState> state_;

    /**
     * @brief Invokes the concrete callable stored in this listener's allocation.
     */
    void (*const invoke_)(Listener&, const void*);

    /**
     * @brief Admission flag checked immediately before dispatch and cleared by cancellation.
     */
    std::atomic<bool> active_{true};
};

}  // namespace XOS::Subscriber::Detail

#endif  // XOS_SUBSCRIBER_LISTENER_H
