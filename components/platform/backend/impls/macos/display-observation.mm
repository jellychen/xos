/**
 * @file display-observation.mm
 * @brief Bridges macOS display notifications to the status worker.
 */

#include "observation.h"

#import <CoreGraphics/CoreGraphics.h>

namespace XOS::Platform::Internal {

/**
 * @brief Refreshes display state after CoreGraphics completes its configuration change.
 * @param flags Platform flags controlling the native call.
 */
void DisplayReconfigured(CGDirectDisplayID, CGDisplayChangeSummaryFlags flags, void*) {
    if (!(flags & kCGDisplayBeginConfigurationFlag)) {
        PublishStatusSignal(StatusTopic::DISPLAY);
    }
}

/**
 * @brief Observes display topology changes reported by CoreGraphics.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacDisplay(SignalStatus signal) {
    struct MacDisplayObservation {
        bool                  registered_ = false;
        std::shared_ptr<void> listener_;

        /**
         * @brief Removes the exact callback and context registered with CoreGraphics.
         */
        ~MacDisplayObservation() {
            if (registered_) {
                CGDisplayRemoveReconfigurationCallback(DisplayReconfigured, this);
            }
        }
    };

    auto watch       = std::make_shared<MacDisplayObservation>();
    watch->listener_ = ListenForStatusSignals(StatusTopic::DISPLAY, std::move(signal));
    if (CGDisplayRegisterReconfigurationCallback(DisplayReconfigured, watch.get()) !=
        kCGErrorSuccess) {
        return {};
    }
    watch->registered_ = true;
    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
}

}  // namespace XOS::Platform::Internal
