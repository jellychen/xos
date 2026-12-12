/**
 * @file status-signals.cc
 * @brief Relays process-wide native status notifications to active subscriptions.
 */

#include "native-observation.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace XOS::Platform::Internal {

namespace {

/**
 * @brief Holds weak registrations in publication order for one status topic.
 */
using SignalListeners = std::vector<std::weak_ptr<SignalStatus>>;

/**
 * @brief Publishes the current listener snapshot for one topic.
 */
struct SignalSlot {
    /**
     * @brief Guards publication and acquisition of the snapshot.
     */
    std::mutex mutex_;
    /**
     * @brief Registrations in callback order. Only an unpublished list can be edited.
     */
    std::shared_ptr<SignalListeners> listeners_;
    /**
     * @brief Set under the mutex before a publisher releases the lock and traverses this list.
     */
    bool published_ = false;
};

/**
 * @brief Locates the topic's independent slot in the process registry.
 * @param topic Status notification topic.
 * @return Topic slot or null when the native provider sends an unknown topic.
 */
SignalSlot* FindSignalSlot(StatusTopic topic) {
    // Native callbacks can arrive during application shutdown.
    constexpr auto kTopicCount = static_cast<std::size_t>(StatusTopic::INPUT_METHOD) + 1;
    using Registry             = std::array<SignalSlot, kTopicCount>;
    const auto index           = static_cast<std::size_t>(topic);
    if (index >= kTopicCount) {
        return nullptr;
    }
    static auto* registry = new Registry{};
    return &(*registry)[index];
}

}  // namespace

/**
 * @brief Registers a worker with a process-level event relay.
 * @param topic Status topic to observe.
 * @param signal Worker wake callback.
 * @return An owning handle that keeps the relay registration alive.
 */
std::shared_ptr<void> ListenForStatusSignals(StatusTopic topic, SignalStatus signal) {
    auto* slot = FindSignalSlot(topic);
    if (!slot || !signal) {
        return {};
    }
    auto            listener = std::make_shared<SignalStatus>(std::move(signal));
    std::lock_guard lock(slot->mutex_);
    auto&           entries = slot->listeners_;
    if (!entries) {
        entries = std::make_shared<SignalListeners>();
    } else if (slot->published_) {
        /*
         * A publisher or reentrant callback may still be traversing the old list.
         * Detach once for the entire batch of registrations before the next notification.
         */
        auto next = std::make_shared<SignalListeners>();
        next->reserve(entries->size() + 1);
        std::copy_if(
            entries->begin(), entries->end(), std::back_inserter(*next), [](const auto& item) {
                return !item.expired();
            });
        entries          = std::move(next);
        slot->published_ = false;
    } else if (entries->size() == entries->capacity()) {
        /*
         * Recover slots from cancelled registrations before growing an unpublished list.
         */
        std::erase_if(*entries, [](const auto& item) { return item.expired(); });
    }
    entries->push_back(listener);
    return listener;
}

/**
 * @brief Wakes each registered worker for the given topic.
 * @param topic Topic supplied by the platform.
 * @param signal Cause of the wake.
 */
void PublishStatusSignal(StatusTopic topic, StatusSignal signal) noexcept {
    try {
        auto* slot = FindSignalSlot(topic);
        if (!slot) {
            return;
        }
        std::shared_ptr<const SignalListeners> listeners;
        {
            std::lock_guard lock(slot->mutex_);
            listeners        = slot->listeners_;
            slot->published_ = static_cast<bool>(listeners);
        }
        if (!listeners) {
            return;
        }
        /*
         * A callback can register or cancel listeners, including its own registration.
         */
        bool foundLive = false;
        for (const auto& weak : *listeners) {
            if (auto listener = weak.lock()) {
                foundLive = true;
                try {
                    (*listener)(signal);
                } catch (...) {
                    // A failed wake must not suppress the other listeners.
                }
            }
        }
        if (!foundLive) {
            /*
             * Subsequent notifications on an idle topic can skip its retired registrations.
             * A registration added during this dispatch already owns a different list.
             */
            std::lock_guard lock(slot->mutex_);
            if (slot->listeners_ == listeners) {
                slot->listeners_.reset();
                slot->published_ = false;
            }
        }
    } catch (...) {
        // An OS notification must never propagate a C++ exception.
    }
}

}  // namespace XOS::Platform::Internal
