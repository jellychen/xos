/**
 * @file bus-state.h
 * @brief Defines the shared registry used by publishers and subscription tokens.
 */

#ifndef XOS_SUBSCRIBER_BUS_STATE_H
#define XOS_SUBSCRIBER_BUS_STATE_H

#include "listener-list.h"
#include "synchronization.h"

#include <atomic>
#include <memory>
#include <typeindex>
#include <unordered_map>

namespace XOS::Subscriber::Detail {

/**
 * @brief Owns listener lists shared by an event bus and temporary token operations.
 */
struct BusState final {
    /**
     * @brief Per-type listener lists kept in registration order.
     */
    using Registry = std::unordered_map<std::type_index, ListenerList>;

    /**
     * @brief Guards access to the registry and each of its lists.
     */
    Mutex mutex_;

    /**
     * @brief Permanent admission gate, written under mutex_ and read by in-flight deliveries.
     */
    std::atomic<bool> closed_{false};

    /**
     * @brief Whether the registry has entries, updated with the registry mutex held.
     */
    std::atomic<bool> has_listeners_{false};

    /**
     * @brief Owns registered listeners until Close moves the registry out without allocating.
     */
    std::unique_ptr<Registry> registry_ = std::make_unique<Registry>();
};

}  // namespace XOS::Subscriber::Detail

#endif  // XOS_SUBSCRIBER_BUS_STATE_H
