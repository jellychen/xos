/**
 * @file subscription.cc
 * @brief Cancels registrations without waiting for selected callbacks.
 */

#include "subscription.h"

#if !defined(XOS_SUBSCRIBER_UNSUPPORTED)
#include "bus-state.h"
#include "listener.h"

#include <utility>

namespace XOS::Subscriber {

namespace {

/**
 * @brief Remove a deactivated listener from its registry.
 * @param listener Listener pinned by the caller until after this function unlocks.
 */
void RemoveListener(const std::shared_ptr<Detail::Listener>& listener) noexcept {
    const auto state = listener->state_.lock();
    if (!state) {
        return;
    }

    // The snapshot may retain the listener. Release it outside the registry lock.
    std::shared_ptr<const Detail::ListenerList::Entries> retired;
    const Detail::Lock                                   lock(state->mutex_);
    if (!state->registry_) {
        // Closing the bus can take the registry after cancellation deactivates the listener.
        return;
    }

    auto&      registry = *state->registry_;
    const auto found    = registry.find(listener->type_);
    auto&      list     = found->second;
    const bool empty    = list.Remove(listener);
    retired             = std::move(list.snapshot_);
    list.observed_      = false;
    if (empty) {
        registry.erase(found);
        if (registry.empty()) {
            state->has_listeners_.store(false);
        }
    }
}

}  // namespace

/**
 * @brief Borrow the listener that identifies the registration.
 * @param listener Registration identified by this token.
 */
Subscription::Subscription(const std::shared_ptr<Detail::Listener>& listener) noexcept
    : listener_(listener) {
}

/**
 * @brief Cancel the owned registration before releasing its token.
 */
Subscription::~Subscription() {
    Unsubscribe();
}

/**
 * @brief Transfer a registration while excluding operations on the source.
 * @param other Token supplying the registration.
 */
Subscription::Subscription(Subscription&& other) noexcept {
    const Detail::Lock lock(other.mutex_);
    listener_ = std::move(other.listener_);
}

/**
 * @brief Replace the token and deactivate the previous registration in one critical section.
 * @param other Token supplying the replacement.
 * @return This token.
 */
Subscription& Subscription::operator=(Subscription&& other) noexcept {
    if (this == &other) {
        return *this;
    }

    // Pin the old listener outside both token locks before removing it from the registry.
    std::shared_ptr<Detail::Listener> previous;
    bool                              removePrevious;
    {
        const Detail::PairLock lock(mutex_, other.mutex_);
        previous       = listener_.lock();
        removePrevious = previous && previous->active_.exchange(false);
        listener_      = std::move(other.listener_);
    }
    if (removePrevious) {
        RemoveListener(previous);
    }
    return *this;
}

/**
 * @brief Disable the listener for existing snapshots and remove it from the live registry.
 */
void Subscription::Unsubscribe() const noexcept {
    // Deactivate under the token lock, so a concurrent transfer sees the cancelled registration.
    std::shared_ptr<Detail::Listener> listener;
    {
        const Detail::Lock lock(mutex_);
        listener = listener_.lock();
        if (!listener || !listener->active_.exchange(false)) {
            return;
        }
    }
    RemoveListener(listener);
}

/**
 * @brief Observe whether the registered listener is still eligible for dispatch.
 * @return True if the registry is live and the listener is still active.
 */
bool Subscription::IsActive() const noexcept {
    // Release pins after the token lock, in case a concurrent close has dropped its ownership.
    std::shared_ptr<Detail::Listener> listener;
    std::shared_ptr<Detail::BusState> state;
    const Detail::Lock                lock(mutex_);
    listener = listener_.lock();
    if (!listener || !listener->active_.load()) {
        return false;
    }
    state = listener->state_.lock();
    return state && !state->closed_.load();
}

}  // namespace XOS::Subscriber
#endif
