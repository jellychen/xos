/**
 * @file wifi-observation.mm
 * @brief Bridges macOS wifi notifications to the status worker.
 */

#include "observation.h"

#import <CoreWLAN/CoreWLAN.h>

/**
 * @brief Wakes one status subscription when CoreWLAN reports a Wi-Fi change.
 */
@interface NXRPlatformWifiObserver : NSObject <CWEventDelegate> {
@public
    XOS::Platform::Internal::SignalStatus signal_;
}
@end

@implementation NXRPlatformWifiObserver

/**
 * @brief Resynchronizes the snapshot after CoreWLAN reconnects.
 */
- (void)clientConnectionInterrupted {
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

/**
 * @brief Requests a fresh CoreWLAN registration after a permanent disconnect.
 */
- (void)clientConnectionInvalidated {
    signal_(XOS::Platform::Internal::StatusSignal::SOURCE_LOST);
}

/**
 * @brief Refreshes the Wi-Fi snapshot after the interface power changes.
 * @param name CoreWLAN interface identifier supplied with the notification.
 */
- (void)powerStateDidChangeForWiFiInterfaceWithName:(NSString*)name {
    (void)name;
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

/**
 * @brief Refreshes the Wi-Fi snapshot after the associated network changes.
 * @param name CoreWLAN interface identifier supplied with the notification.
 */
- (void)ssidDidChangeForWiFiInterfaceWithName:(NSString*)name {
    (void)name;
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

/**
 * @brief Refreshes the Wi-Fi snapshot after a link transition.
 * @param name CoreWLAN interface identifier supplied with the notification.
 */
- (void)linkDidChangeForWiFiInterfaceWithName:(NSString*)name {
    (void)name;
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

/**
 * @brief Refreshes signal and transmit-rate data after a CoreWLAN notification.
 * @param name CoreWLAN interface identifier supplied with the notification.
 * @param rssi Reported signal strength in dBm.
 * @param rate Reported transmit rate in megabits per second.
 */
- (void)linkQualityDidChangeForWiFiInterfaceWithName:(NSString*)name
                                                rssi:(NSInteger)rssi
                                        transmitRate:(double)rate {
    (void)name;
    (void)rssi;
    (void)rate;
    signal_(XOS::Platform::Internal::StatusSignal::REFRESH);
}

@end

namespace XOS::Platform::Internal {

/**
 * @brief Keeps the CoreWLAN client and its delegate alive together.
 */
struct MacWifiObservation {
    CWWiFiClient*            client_   = [CWWiFiClient new];
    NXRPlatformWifiObserver* delegate_ = [NXRPlatformWifiObserver new];

    /**
     * @brief Stops CoreWLAN event delivery before dropping the delegate.
     */
    ~MacWifiObservation() {
        [client_ stopMonitoringAllEventsAndReturnError:nullptr];
        client_.delegate = nil;
    }
};

/**
 * @brief Observes CoreWLAN link, signal, and power state changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacWifi(SignalStatus signal) {
    auto watch                = std::make_shared<MacWifiObservation>();
    watch->delegate_->signal_ = std::move(signal);
    watch->client_.delegate   = watch->delegate_;
    bool observing            = false;
    for (const auto type :
         {CWEventTypePowerDidChange,
          CWEventTypeSSIDDidChange,
          CWEventTypeLinkDidChange,
          CWEventTypeLinkQualityDidChange}) {
        observing |= [watch->client_ startMonitoringEventWithType:type error:nullptr];
    }
    return observing ? NativeObservation{ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)}
                     : NativeObservation{};
}

}  // namespace XOS::Platform::Internal
