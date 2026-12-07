/**
 * @file status-signals.cc
 * @brief Relays process-wide native status notifications to active subscriptions.
 */

#include "native-observation.h"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

namespace XOS::Platform::Internal {

namespace {

/**
 * @brief Pairs the target topic with a worker wake callback.
 */
using SignalListener = std::pair<StatusTopic, SignalStatus>;

/**
 * @brief Tracks the workers interested in process-wide notifications.
 */
struct SignalRegistry {
    std::mutex                                 mutex_;
    std::vector<std::weak_ptr<SignalListener>> listeners_;
};

/**
 * @brief Obtains a registry that outlives system callback delivery.
 * @return The shared process registry.
 */
SignalRegistry& Signals() {
    // Native callbacks can arrive during application shutdown.
    static auto* registry = new SignalRegistry;
    return *registry;
}

}  // namespace

/**
 * @brief Registers a worker with a process-level event relay.
 * @param topic Status topic to observe.
 * @param signal Worker wake callback.
 * @return An owning handle that keeps the relay registration alive.
 */
std::shared_ptr<void> ListenForStatusSignals(StatusTopic topic, SignalStatus signal) {
    auto  listener = std::make_shared<SignalListener>(SignalListener{topic, std::move(signal)});
    auto& registry = Signals();
    std::lock_guard lock(registry.mutex_);
    std::erase_if(registry.listeners_, [](const auto& item) { return item.expired(); });
    registry.listeners_.push_back(listener);
    return listener;
}

/**
 * @brief Wakes each registered worker for the given topic.
 * @param topic Topic supplied by the platform.
 * @param signal Cause of the wake.
 */
void PublishStatusSignal(StatusTopic topic, StatusSignal signal) noexcept {
    try {
        std::vector<std::shared_ptr<SignalListener>> active;
        auto&                                        registry = Signals();
        {
            std::lock_guard lock(registry.mutex_);
            for (const auto& weak : registry.listeners_) {
                if (auto listener = weak.lock(); listener && listener->first == topic) {
                    active.push_back(std::move(listener));
                }
            }
        }
        for (const auto& listener : active) {
            listener->second(signal);
        }
    } catch (...) {
        // An OS notification must never propagate a C++ exception.
    }
}

}  // namespace XOS::Platform::Internal
