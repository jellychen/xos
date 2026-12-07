/**
 * @file power-observation.mm
 * @brief Bridges macOS power notifications to the status worker.
 */

#include "observation.h"

#include "../../apple-observation.h"

#import <IOKit/ps/IOPowerSources.h>

namespace XOS::Platform::Internal {

/**
 * @brief Owns the IOKit power source and Foundation power mode registrations.
 */
struct MacPowerObservation {
    CFRunLoopSourceRef    power_ = nullptr;
    FoundationObservation notifications_;
    std::shared_ptr<void> listener_;

    /**
     * @brief Invalidates the run-loop source before releasing the IOKit registration.
     */
    ~MacPowerObservation() {
        if (power_) {
            CFRunLoopSourceInvalidate(power_);
            CFRelease(power_);
        }
    }
};

/**
 * @brief Observes changes to power sources and low-power mode.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacPower(SignalStatus signal) {
    auto observation       = std::make_shared<MacPowerObservation>();
    observation->listener_ = ListenForStatusSignals(StatusTopic::POWER, signal);
    observation->power_    = IOPSNotificationCreateRunLoopSource(
        [](void*) { PublishStatusSignal(StatusTopic::POWER); }, nullptr);
    if (observation->power_) {
        CFRunLoopAddSource(CFRunLoopGetMain(), observation->power_, kCFRunLoopCommonModes);
        CFRunLoopWakeUp(CFRunLoopGetMain());
    }
    if (@available(macOS 12, *)) {
        observation->notifications_.Add(
            NSProcessInfoPowerStateDidChangeNotification, nil, std::move(signal));
    }
    if (!observation->power_ && observation->notifications_.tokens_.count == 0) {
        return {};
    }

    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(observation)};
}

}  // namespace XOS::Platform::Internal
