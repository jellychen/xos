/**
 * @file apple-mobile-status.mm
 * @brief Reads UIKit device status and selects native observers.
 */

#include "apple-status.h"
#include "apple-observation.h"
#include "apple-audio-observation.h"

#import <AVFoundation/AVFoundation.h>
#import <UIKit/UIKit.h>

#include <TargetConditionals.h>

#include <cmath>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

std::mutex                 battery_mutex;
std::optional<PowerStatus> battery;

/**
 * @brief Reads UIKit battery state on the main thread and publishes a change to the cached
 * snapshot.
 */
void UpdateBattery() {
    UIDevice*   device = UIDevice.currentDevice;
    PowerStatus power;
    const auto  level = device.batteryLevel;
    if (level >= 0 && level <= 1) {
        power.battery_present_ = true;
        power.battery_percent_ = ValidPercent(std::lround(level * 100));
    }
    switch (device.batteryState) {
    case UIDeviceBatteryStateUnplugged:
        power.external_power_ = false;
        power.source_         = PowerSource::BATTERY;
        power.charging_       = ChargeState::DISCHARGING;
        break;
    case UIDeviceBatteryStateCharging:
        power.external_power_ = true;
        power.charging_       = ChargeState::CHARGING;
        break;
    case UIDeviceBatteryStateFull:
        power.external_power_ = true;
        power.charging_       = ChargeState::FULL;
        break;
    default: break;
    }
    power.battery_saver_ = NSProcessInfo.processInfo.lowPowerModeEnabled;
    bool changed         = false;
    {
        std::lock_guard lock(battery_mutex);
        changed = !battery || *battery != power;
        battery = power;
    }
    if (changed) {
        PublishStatusSignal(StatusTopic::POWER);
    }
}

/**
 * @brief Enables UIKit battery events and refreshes the cache whenever the app becomes active.
 */
void StartBatteryMonitoring() {
    UIDevice.currentDevice.batteryMonitoringEnabled = YES;
    NSNotificationCenter* notifications             = NSNotificationCenter.defaultCenter;
    for (NSString* name in @[
             UIDeviceBatteryLevelDidChangeNotification,
             UIDeviceBatteryStateDidChangeNotification,
             NSProcessInfoPowerStateDidChangeNotification,
             UIApplicationDidBecomeActiveNotification
         ]) {
        [notifications addObserverForName:name
                                   object:nil
                                    queue:NSOperationQueue.mainQueue
                               usingBlock:^(NSNotification*) {
                                 UpdateBattery();
                               }];
    }
    UpdateBattery();
}

/**
 * @brief Returns the latest power snapshot while UIKit state stays on the main thread.
 * @return The battery and power snapshot or the provider error.
 */
Result<PowerStatus> AppleMobilePower() {
    @autoreleasepool {
        static dispatch_once_t once;
        dispatch_once(&once, ^{
          if (NSThread.isMainThread) {
              StartBatteryMonitoring();
          } else {
              dispatch_async(dispatch_get_main_queue(), ^{
                StartBatteryMonitoring();
              });
          }
        });
        std::lock_guard lock(battery_mutex);
        return battery ? Result<PowerStatus>(*battery)
                       : Result<PowerStatus>(Unavailable("UIKit battery monitoring is starting"));
    }
}

#if !TARGET_OS_VISION
std::atomic<int> app_brightness{-1};
std::atomic<bool> can_set_brightness{false};
std::atomic<bool> brightness_refresh_pending{false};

/**
 * @brief Resolves the only UIKit screen that supports system brightness, even without a scene.
 * @return The main screen or nil when UIKit cannot provide one.
 */
UIScreen* MainBrightnessScreen() {
    // A window scene can refer to an external screen, which does not support this property.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return UIScreen.mainScreen;
#pragma clang diagnostic pop
}

/**
 * @brief Checks whether an active foreground window scene is on the main brightness display.
 * @param disconnected Optional scene already leaving the application.
 * @return The main screen when an active scene uses it, or nil otherwise.
 */
UIScreen* ForegroundScreen(UIScene* disconnected = nil) {
    UIScreen* main = MainBrightnessScreen();
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (scene != disconnected && scene.activationState == UISceneActivationStateForegroundActive &&
            [scene isKindOfClass:UIWindowScene.class] && ((UIWindowScene*)scene).screen == main) {
            return main;
        }
    }
    return nil;
}

/**
 * @brief Reads the main display and refreshes subscribers without requiring window focus.
 * @param disconnected Optional scene that has just detached from the app.
 */
void UpdateBrightness(UIScene* disconnected = nil) {
    can_set_brightness.store(ForegroundScreen(disconnected) != nil);
    UIScreen* screen = MainBrightnessScreen();
    const int value  = screen ? static_cast<int>(std::lround(screen.brightness * 100)) : -1;
    if (app_brightness.exchange(value) != value) {
        PublishStatusSignal(StatusTopic::DISPLAY);
    }
}

/**
 * @brief Observes UIKit screen brightness and application lifecycle notifications.
 */
void StartDisplayMonitoring() {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      dispatch_async(dispatch_get_main_queue(), ^{
        NSNotificationCenter* notifications = NSNotificationCenter.defaultCenter;
        [notifications addObserverForName:UIScreenBrightnessDidChangeNotification
                                   object:nil
                                    queue:NSOperationQueue.mainQueue
                               usingBlock:^(NSNotification*) {
                                 UpdateBrightness();
                               }];
        for (NSString* name in @[UISceneWillConnectNotification, UISceneDidActivateNotification,
                                UISceneDidEnterBackgroundNotification, UISceneDidDisconnectNotification]) {
            [notifications addObserverForName:name
                                       object:nil
                                        queue:NSOperationQueue.mainQueue
                                   usingBlock:^(NSNotification* notice) {
                                     UpdateBrightness([notice.name isEqualToString:UISceneDidDisconnectNotification]
                                                          ? notice.object : nil);
                                   }];
        }
        [notifications addObserverForName:UISceneWillDeactivateNotification
                                   object:nil
                                    queue:NSOperationQueue.mainQueue
                               usingBlock:^(NSNotification*) {
                                 can_set_brightness.store(false);
                               }];
        UpdateBrightness();
      });
    });
}

/**
 * @brief Returns the cached screen brightness, initializing monitoring on the main thread.
 * @return Display state or an error obtaining it.
 */
Result<DisplayStatus> IOSDisplay() {
    @autoreleasepool {
        StartDisplayMonitoring();
        if (NSThread.isMainThread) {
            UpdateBrightness();
        } else if (!brightness_refresh_pending.exchange(true)) {
            // Reconcile missed UIKit notifications without tying cancellation to the main queue.
            dispatch_async(dispatch_get_main_queue(), ^{
              UpdateBrightness();
              brightness_refresh_pending.store(false);
            });
        }
        const auto level = ValidPercent(app_brightness.load());
        return level ? Result<DisplayStatus>(DisplayStatus{level, std::nullopt, true})
                     : Result<DisplayStatus>(Unavailable("The iOS main display is unavailable"));
    }
}

/**
 * @brief Submits a screen-brightness change to UIKit on the main thread.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult IOSSetBrightness(int percent) {
    @autoreleasepool {
        if (NSThread.isMainThread) {
            UIScreen* screen = ForegroundScreen();
            if (!screen) {
                return Unavailable("No active iOS display scene");
            }
            screen.brightness = percent / 100.0;
            UpdateBrightness();
        } else {
            StartDisplayMonitoring();
            if (!can_set_brightness.load()) {
                return Unavailable("No active iOS display scene");
            }
            dispatch_async(dispatch_get_main_queue(), ^{
              ForegroundScreen().brightness = percent / 100.0;
              UpdateBrightness();
            });
        }
        return std::monostate{};
    }
}
#endif

/**
 * @brief Reports which UIKit device controls have an available native entry point.
 * @param control Native system control to check or invoke.
 * @return Current service availability, including permission or support limits.
 */
Availability AppleMobileControl(SystemControl control) {
#if !TARGET_OS_VISION
    if (control == SystemControl::BRIGHTNESS) {
        StartDisplayMonitoring();
        if (NSThread.isMainThread) {
            return ForegroundScreen() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
        }
        return can_set_brightness.load() ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    }
#endif
    return control == SystemControl::REQUEST_BLUETOOTH_ACCESS ? AppleBluetoothAccess()
                                                              : Availability::UNSUPPORTED;
}

/**
 * @brief Describes where UIKit uses native events alone or supplements them with sampling.
 * @param topic System status topic to inspect or observe.
 * @return The preferred event source before native registration.
 */
ObservationSource AppleMobileObservationSource(StatusTopic topic) {
    switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObservationSource::NATIVE_AND_SAMPLED;
    case StatusTopic::POWER:
#if !TARGET_OS_VISION
    case StatusTopic::DISPLAY:
#endif
    case StatusTopic::CLIPBOARD:
    case StatusTopic::CLOCK:
    case StatusTopic::BLUETOOTH:
    case StatusTopic::AUDIO:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::CAMERAS:
    case StatusTopic::AUDIO_DEVICES:
    case StatusTopic::CALENDAR:      return ObservationSource::NATIVE_AND_SAMPLED;
    default:                         return ObservationSource::SAMPLED;
    }
}

/**
 * @brief Chooses the native notification source for the requested device topic.
 * @param topic System status topic to inspect or observe.
 * @param signal Callback that wakes the owning event worker.
 * @return Native registration with its owning lifetime token, or an empty token.
 */
NativeObservation ObserveAppleMobileStatus(StatusTopic topic, SignalStatus signal) {
    @autoreleasepool {
        switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObserveAppleNetworkInterfaces(std::move(signal));
        case StatusTopic::CLOCK:         return ObserveAppleClock(std::move(signal));
        case StatusTopic::CALENDAR:      return ObserveAppleCalendar(std::move(signal));
        case StatusTopic::AUDIO:
        case StatusTopic::AUDIO_DEVICES: return ObserveAppleAudio(std::move(signal));
        case StatusTopic::CAMERAS:       return ObserveAppleCameras(std::move(signal));
        case StatusTopic::INPUT_DEVICES: return ObserveAppleInputDevices(std::move(signal));
        case StatusTopic::CLIPBOARD:     return ObserveNativeClipboard(std::move(signal));
        case StatusTopic::POWER:
#if !TARGET_OS_VISION
        case StatusTopic::DISPLAY:
#endif
        case StatusTopic::BLUETOOTH:
            return {
                AppleMobileObservationSource(topic),
                ListenForStatusSignals(topic, std::move(signal))};
        default: return {};
        }
    }
}

}  // namespace

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .power_     = AppleMobilePower,
        .clock_     = AppleClockStatus,
        .bluetooth_ = AppleBluetoothStatus,
        .audio_     = ReadAppleAudioStatus,
#if !TARGET_OS_VISION
        .display_ = IOSDisplay,
#endif
        .control_                  = AppleMobileControl,
        .request_bluetooth_access_ = RequestAppleBluetoothAccess,
#if !TARGET_OS_VISION
        .set_brightness_ = IOSSetBrightness,
#endif
        .calendar_        = AppleCalendarStatus,
        .status_source_   = AppleMobileObservationSource,
        .observe_         = ObserveAppleMobileStatus,
        .clipboard_       = ReadNativeClipboardStatus,
        .read_clipboard_  = ReadNativeClipboardText,
        .write_clipboard_ = WriteNativeClipboardText,
        .audio_devices_   = ReadNativeAudioDevices,
        .supports_status_ = SupportsAppleCameraStatus,
        .cameras_         = ReadNativeCameras,
        .input_devices_   = ReadNativeInputDevices,
        .network_interfaces_ = NativeNetworkInterfaceReader()};
    return adapter;
}

}  // namespace XOS::Platform::Internal
