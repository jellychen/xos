/**
 * @file apple-network-interfaces.mm
 * @brief Observes Apple system path changes without creating a network connection.
 */

#include "network-interface-native.h"

#import <Network/Network.h>
#import <dispatch/dispatch.h>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Owns a path monitor while the portable worker receives refresh signals.
 */
struct NetworkMonitor {
    /**
     * @brief Monitor assigned to a serial dispatch queue.
     */
    nw_path_monitor_t monitor_ = nw_path_monitor_create();

    /**
     * @brief Cancels further updates before the monitor is released.
     */
    ~NetworkMonitor() {
        if (monitor_) {
            nw_path_monitor_cancel(monitor_);
        }
    }
};

}  // namespace

/**
 * @brief Uses path changes to supplement sampled reads of local interface addresses.
 * @param signal Callback that wakes the portable inventory worker.
 * @return Owning monitor token or an empty token when the runtime cannot create one.
 */
NativeObservation ObserveAppleNetworkInterfaces(SignalStatus signal) {
    if (@available(macOS 10.14, iOS 12.0, tvOS 12.0, watchOS 5.0, visionOS 1.0, *)) {
        auto watch = std::make_shared<NetworkMonitor>();
        if (!watch->monitor_) {
            return {};
        }
        nw_path_monitor_set_queue(
            watch->monitor_,
            dispatch_queue_create("nxr.platform.network-interfaces", DISPATCH_QUEUE_SERIAL));
        // The monitor owns a copy of the refresh callback until queued deliveries are drained.
        nw_path_monitor_set_update_handler(watch->monitor_, ^(nw_path_t) {
          try {
              signal(StatusSignal::REFRESH);
          } catch (...) {
              // Periodic inventory reads remain available after a callback delivery failure.
          }
        });
        nw_path_monitor_start(watch->monitor_);
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
    }
    return {};
}

}  // namespace XOS::Platform::Internal
