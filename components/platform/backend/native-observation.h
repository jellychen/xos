/**
 * @file native-observation.h
 * @brief A platform event source and its registration lifetime.
 */

#ifndef NXR_PLATFORM_BACKEND_NATIVE_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_NATIVE_OBSERVATION_H

#include "status/status-kind.h"

#include <functional>
#include <memory>

namespace XOS::Platform::Internal {

/**
 * @brief Requests a refresh or a change in the native observation session.
 */
enum class StatusSignal {
    /**
     * @brief Re-read the snapshot and compare it with the previous one.
     */
    REFRESH,
    /**
     * @brief Report that the system set its wall clock.
     */
    CLOCK_ADJUSTED,
    /**
     * @brief Report that unexposed data has changed, such as calendar entries.
     */
    INVALIDATED,
    /**
     * @brief Recover from a registration that stopped delivering notifications.
     */
    SOURCE_LOST,
    /**
     * @brief Reattach promptly after the observed object changes.
     */
    RECONFIGURE
};

/**
 * @brief Wakes a worker without calling the application callback directly.
 */
using SignalStatus = std::function<void(StatusSignal)>;

/**
 * @brief Holds a platform registration while its worker has an active subscription.
 */
struct NativeObservation {
    /**
     * @brief Active source after a successful registration.
     */
    ObservationSource source_ = ObservationSource::SAMPLED;

    /**

     * @brief Owning token that unregisters the native callbacks when released.

     */
    std::shared_ptr<void> lifetime_;
};

/**
 * @brief Registers a worker with a process-level event relay.
 * @param topic Status topic to observe.
 * @param signal Worker wake callback.
 * @return An owning handle that keeps the relay registration alive.
 */
std::shared_ptr<void> ListenForStatusSignals(StatusTopic topic, SignalStatus signal);

/**
 * @brief Wakes each registered worker for the given topic.
 * @param topic Topic supplied by the platform.
 * @param signal Cause of the wake.
 */
void PublishStatusSignal(StatusTopic topic, StatusSignal signal = StatusSignal::REFRESH) noexcept;

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_NATIVE_OBSERVATION_H
