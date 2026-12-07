/**
 * @file listener-list.h
 * @brief Keeps the registered listeners and a shared dispatch snapshot for one event type.
 */

#ifndef XOS_SUBSCRIBER_LISTENER_LIST_H
#define XOS_SUBSCRIBER_LISTENER_LIST_H

#include <memory>
#include <vector>

namespace XOS::Subscriber::Detail {

struct Listener;

/**
 * @brief Owns one event type's listeners through registration and dispatch.
 * @details The bus mutex protects both fields. Mutations invalidate the snapshot and release
 *          it after dropping the mutex. An in-flight publisher can retain an older snapshot.
 */
struct ListenerList {
    /**
     * @brief Ordered entries borrowed through an immutable snapshot during dispatch.
     */
    using Entries = std::vector<std::shared_ptr<Listener>>;

    /**
     * @brief Authoritative list of listeners for new dispatches.
     */
    Entries entries_;

    /**
     * @brief Reusable copy made when successive publishes see the same registrations.
     */
    std::shared_ptr<const Entries> snapshot_{};

    /**
     * @brief Whether a publish has already observed the current multi-listener list.
     */
    bool observed_ = false;
};

}  // namespace XOS::Subscriber::Detail

#endif  // XOS_SUBSCRIBER_LISTENER_LIST_H
