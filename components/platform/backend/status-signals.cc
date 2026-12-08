/**
 * @file status-signals.cc
 * @brief Relays process-wide native status notifications to active subscriptions.
 */

#include "native-observation.h"

#include <array>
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
     * @brief Immutable registrations borrowed by in-flight notifications.
     */
    std::shared_ptr<const SignalListeners> listeners_;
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
    auto            next     = std::make_shared<SignalListeners>();
    std::lock_guard lock(slot->mutex_);
    if (const auto& previous = slot->listeners_) {
        next->reserve(previous->size() + 1);
        for (const auto& item : *previous) {
            if (!item.expired()) {
                next->push_back(item);
            }
        }
    }
    next->push_back(listener);
    slot->listeners_ = std::move(next);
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
            listeners = slot->listeners_;
        }
        if (!listeners) {
            return;
        }
        // Registrations can change while a notification is in flight.
        for (const auto& weak : *listeners) {
            if (auto listener = weak.lock()) {
                try {
                    (*listener)(signal);
                } catch (...) {
                    // A failed wake must not suppress the other listeners.
                }
            }
        }
    } catch (...) {
        // An OS notification must never propagate a C++ exception.
    }
}

}  // namespace XOS::Platform::Internal
