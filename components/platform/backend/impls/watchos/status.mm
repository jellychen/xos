/**
 * @file status.mm
 * @brief Provides watchOS status snapshots and supported Apple notification sources.
 */

#include "../../apple-audio-observation.h"
#include "../../apple-observation.h"
#include "../../apple-status.h"

#import <WatchKit/WatchKit.h>

#include <atomic>
#include <cmath>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Coordinates main-thread WatchKit reads with background status workers.
 */
struct WatchBatteryCache {
    // A pending main-queue read serves all concurrent subscribers.
    std::atomic<bool>          pending_{false};
    std::mutex                 mutex_;
    std::optional<PowerStatus> snapshot_;
};

/**
 * @brief Returns the cache retained while the host can still execute queued work.
 * @return The process-wide watchOS battery cache.
 */
WatchBatteryCache& BatteryCache() {
    static auto* cache = new WatchBatteryCache;
    return *cache;
}

/**
 * @brief Updates battery data from WatchKit on the application's main thread.
 */
void RefreshBattery() {
    if (@available(watchOS 4.0, *)) {
        @autoreleasepool {
            WKInterfaceDevice* device = WKInterfaceDevice.currentDevice;
            if (!device.isBatteryMonitoringEnabled) {
                device.batteryMonitoringEnabled = YES;
            }
            PowerStatus power;
            const auto  level = device.batteryLevel;
            if (device && level >= 0 && level <= 1) {
                power.battery_present_ = true;
                power.battery_percent_ = ValidPercent(std::lround(level * 100));
            }
            switch (device.batteryState) {
            case WKInterfaceDeviceBatteryStateUnplugged:
                power.external_power_ = false;
                power.source_         = PowerSource::BATTERY;
                power.charging_       = ChargeState::DISCHARGING;
                break;
            case WKInterfaceDeviceBatteryStateCharging:
                power.external_power_ = true;
                power.charging_       = ChargeState::CHARGING;
                break;
            case WKInterfaceDeviceBatteryStateFull:
                power.external_power_ = true;
                power.charging_       = ChargeState::FULL;
                break;
            default: break;
            }
            if (@available(watchOS 9.0, *)) {
                power.battery_saver_ = NSProcessInfo.processInfo.lowPowerModeEnabled;
            }
            auto& cache = BatteryCache();
            bool  changed;
            {
                std::lock_guard lock(cache.mutex_);
                changed         = cache.snapshot_ != power;
                cache.snapshot_ = power;
            }
            if (changed) {
                PublishStatusSignal(StatusTopic::POWER);
            }
        }
    }
}

/**
 * @brief Coalesces concurrent requests for a battery read on the main queue.
 */
void RequestBatteryRefresh() {
    if (!BatteryCache().pending_.exchange(true)) {
        dispatch_async(dispatch_get_main_queue(), ^{
          RefreshBattery();
          BatteryCache().pending_.store(false);
        });
    }
}

/**
 * @brief Reads battery level and charging state without blocking the WatchKit main queue.
 * @return The latest sample, an initializing-service error, or an unsupported version error.
 */
Result<PowerStatus> WatchPower() {
    if (@available(watchOS 4.0, *)) {
        if (NSThread.isMainThread) {
            RefreshBattery();
        } else {
            RequestBatteryRefresh();
        }
        auto&           cache = BatteryCache();
        std::lock_guard lock(cache.mutex_);
        return cache.snapshot_
                   ? Result<PowerStatus>(*cache.snapshot_)
                   : Result<PowerStatus>(Unavailable("WatchKit battery data is initializing"));
    }
    return Unsupported();
}

/**
 * @brief Checks the deployment version for native battery status support.
 * @param topic Status topic proposed for reading or subscription.
 * @return False for a battery query on watchOS versions before WatchKit offers it.
 */
bool SupportsWatchStatus(StatusTopic topic) {
    if (@available(watchOS 4.0, *)) {
        return true;
    }
    return topic != StatusTopic::POWER;
}

/**
 * @brief Checks authorization for a Watch application to access Bluetooth status.
 * @param control Control capability to inspect.
 * @return Bluetooth access availability or unsupported for other controls.
 */
Availability WatchControl(SystemControl control) {
    return control == SystemControl::REQUEST_BLUETOOTH_ACCESS ? AppleBluetoothAccess()
                                                              : Availability::UNSUPPORTED;
}

/**
 * @brief Reports which Watch status topics have native notifications.
 * @param topic Status topic inspected before registration.
 * @return Native-assisted or sampled delivery.
 */
ObservationSource WatchObservationSource(StatusTopic topic) {
    switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObservationSource::NATIVE_AND_SAMPLED;
    case StatusTopic::POWER:
        if (@available(watchOS 9.0, *)) {
            return ObservationSource::NATIVE_AND_SAMPLED;
        }
        return ObservationSource::SAMPLED;
    case StatusTopic::CLOCK:
    case StatusTopic::CALENDAR:
    case StatusTopic::BLUETOOTH:
    case StatusTopic::AUDIO:
    case StatusTopic::AUDIO_DEVICES: return ObservationSource::NATIVE_AND_SAMPLED;
    default:                         return ObservationSource::SAMPLED;
    }
}

/**
 * @brief Observes low power mode and wakes workers after a new battery sample is published.
 * @param signal Callback that wakes the owning event worker.
 * @return Registration and the source available on this watchOS version.
 */
NativeObservation ObserveWatchPower(SignalStatus signal) {
    @autoreleasepool {
        struct PowerObservation {
            FoundationObservation notifications_;
            std::shared_ptr<void> sample_ready_;
        };

        auto observation           = std::make_shared<PowerObservation>();
        observation->sample_ready_ = ListenForStatusSignals(StatusTopic::POWER, std::move(signal));
        if (@available(watchOS 9.0, *)) {
            if (observation->notifications_.Add(
                    NSProcessInfoPowerStateDidChangeNotification, nil, [](StatusSignal) {
                        RequestBatteryRefresh();
                    })) {
                return {ObservationSource::NATIVE_AND_SAMPLED, std::move(observation)};
            }
        }
        return {ObservationSource::SAMPLED, std::move(observation)};
    }
}

/**
 * @brief Starts a Watch status notification source when one is exposed by the SDK.
 * @param topic Status topic to observe.
 * @param signal Application-independent callback for the next status read.
 * @return Owning notification registration or an empty sampling fallback.
 */
NativeObservation WatchObserve(StatusTopic topic, SignalStatus signal) {
    switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObserveAppleNetworkInterfaces(std::move(signal));
    case StatusTopic::POWER:         return ObserveWatchPower(std::move(signal));
    case StatusTopic::CLOCK:         return ObserveAppleClock(std::move(signal));
    case StatusTopic::CALENDAR:      return ObserveAppleCalendar(std::move(signal));
    case StatusTopic::AUDIO:
    case StatusTopic::AUDIO_DEVICES: return ObserveAppleAudio(std::move(signal));
    case StatusTopic::BLUETOOTH:
        return {WatchObservationSource(topic), ListenForStatusSignals(topic, std::move(signal))};
    default: return {};
    }
}

}  // namespace

/**
 * @brief Exposes the system status supported by the native Watch application runtime.
 * @return The watchOS adapter with unsupported operations left unset.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .power_                    = WatchPower,
        .clock_                    = AppleClockStatus,
        .bluetooth_                = AppleBluetoothStatus,
        .audio_                    = ReadAppleAudioStatus,
        .control_                  = WatchControl,
        .request_bluetooth_access_ = RequestAppleBluetoothAccess,
        .calendar_                 = AppleCalendarStatus,
        .status_source_            = WatchObservationSource,
        .observe_                  = WatchObserve,
        .audio_devices_            = ReadNativeAudioDevices,
        .supports_status_          = SupportsWatchStatus,
        .network_interfaces_ = NativeNetworkInterfaceReader()};
    return adapter;
}

}  // namespace XOS::Platform::Internal
