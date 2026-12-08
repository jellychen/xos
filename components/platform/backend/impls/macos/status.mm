/**
 * @file status.mm
 * @brief Reads macOS device status and selects native observers.
 */

#include "../../apple-status.h"
#include "../../pointer-internal.h"
#include "../../apple-observation.h"
#include "input-method.h"
#include "observation.h"

#import <AudioToolbox/AudioHardwareService.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreWLAN/CoreWLAN.h>
#import <IOKit/graphics/IOGraphicsLib.h>
#import <IOKit/ps/IOPSKeys.h>
#import <IOKit/ps/IOPowerSources.h>

#include <cmath>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Reads the home volume trash status using the filesystem provider.
 * @return Trash status for the visible scope or an error obtaining it.
 */
Result<TrashStatus> MacTrash() {
    @autoreleasepool {
        NSError*         error = nil;
        NSFileManager*   files = NSFileManager.defaultManager;
        NSURL*           trash = [files URLForDirectory:NSTrashDirectory
                                     inDomain:NSUserDomainMask
                            appropriateForURL:nil
                                       create:NO
                                        error:&error];
        NSArray<NSURL*>* items = trash ? [files contentsOfDirectoryAtURL:trash
                                              includingPropertiesForKeys:nil
                                                                 options:0
                                                                   error:&error]
                                       : nil;
        if (!items) {
            const auto code = error.code;
            if (code == NSFileNoSuchFileError || code == NSFileReadNoSuchFileError) {
                return TrashStatus{TrashState::EMPTY, TrashScope::HOME_VOLUME, 0, std::nullopt};
            }
            if (code == NSFileReadNoPermissionError) {
                return Error{ErrorCode::PERMISSION_DENIED, "Access to the macOS Trash was denied"};
            }
            return Unavailable("The current user's macOS Trash could not be read");
        }
        std::uint64_t count = 0;
        for (NSURL* item in items) {
            if (![item.lastPathComponent isEqualToString:@".DS_Store"]) {
                ++count;
            }
        }
        return TrashStatus{
            count ? TrashState::NON_EMPTY : TrashState::EMPTY,
            TrashScope::HOME_VOLUME,
            count,
            std::nullopt};
    }
}

/**
 * @brief Combines IOKit battery and source values into the portable power snapshot.
 * @return The battery and power snapshot or the provider error.
 */
Result<PowerStatus> MacPower() {
    @autoreleasepool {
        id snapshot = CFBridgingRelease(IOPSCopyPowerSourcesInfo());
        if (!snapshot) {
            return Unavailable("IOKit power information is unavailable");
        }
        NSArray* sources =
            CFBridgingRelease(IOPSCopyPowerSourcesList((__bridge CFTypeRef)snapshot));
        if (!sources) {
            return Unavailable("IOKit power source enumeration is unavailable");
        }
        PowerStatus power;
        power.battery_present_ = false;
        NSString* source =
            (__bridge NSString*)IOPSGetProvidingPowerSourceType((__bridge CFTypeRef)snapshot);
        if ([source isEqualToString:@kIOPSACPowerValue]) {
            power.source_         = PowerSource::AC;
            power.external_power_ = true;
        } else if ([source isEqualToString:@kIOPSBatteryPowerValue]) {
            power.source_         = PowerSource::BATTERY;
            power.external_power_ = false;
        } else if ([source isEqualToString:@kIOPMUPSPowerKey]) {
            power.source_ = PowerSource::UPS;
        }
        id adapter = CFBridgingRelease(IOPSCopyExternalPowerAdapterDetails());
        if (adapter) {
            power.external_power_ = true;
        }

        unsigned batteries = 0;
        for (id item in sources) {
            NSDictionary* info = (__bridge NSDictionary*)IOPSGetPowerSourceDescription(
                (__bridge CFTypeRef)snapshot, (__bridge CFTypeRef)item);
            if (![info[@kIOPSTypeKey] isEqualToString:@kIOPSInternalBatteryType] ||
                (info[@kIOPSIsPresentKey] && ![info[@kIOPSIsPresentKey] boolValue])) {
                continue;
            }
            ++batteries;
            power.battery_present_ = true;
            NSNumber* current      = info[@kIOPSCurrentCapacityKey];
            NSNumber* max          = info[@kIOPSMaxCapacityKey];
            if (current && max.doubleValue > 0 && current.doubleValue >= 0 &&
                current.doubleValue <= max.doubleValue) {
                power.battery_percent_ =
                    ValidPercent(std::lround(current.doubleValue * 100 / max.doubleValue));
            }
            NSNumber* charging = info[@kIOPSIsChargingKey];
            if ([charging boolValue]) {
                power.charging_ = ChargeState::CHARGING;
            } else if (power.source_ == PowerSource::BATTERY) {
                power.charging_ = ChargeState::DISCHARGING;
            } else if (charging) {
                power.charging_ =
                    power.battery_percent_ == 100 ? ChargeState::FULL : ChargeState::NOT_CHARGING;
            }
        }
        if (batteries > 1) {
            power.battery_percent_ = std::nullopt;
            power.charging_        = ChargeState::UNKNOWN;
        }
        if (@available(macOS 12.0, *)) {
            power.battery_saver_ = NSProcessInfo.processInfo.lowPowerModeEnabled;
        }
        return power;
    }
}

/**
 * @brief Reads a typed property from the chosen CoreAudio device.
 * @return True when CoreAudio successfully read the requested property.
 */
template <typename T>
bool AudioProperty(AudioObjectID object, const AudioObjectPropertyAddress& address, T& value) {
    UInt32 size = sizeof(value);
    return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) == noErr &&
           size == sizeof(value);
}

/**
 * @brief Resolves the CoreAudio output device currently selected by the system.
 * @return The current CoreAudio output device or an unknown device ID.
 */
AudioDeviceID DefaultAudioOutput() {
    const AudioObjectPropertyAddress address{
        kAudioHardwarePropertyDefaultOutputDevice,
        kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain};
    AudioDeviceID device = kAudioObjectUnknown;
    AudioProperty(kAudioObjectSystemObject, address, device);
    return device;
}

/**
 * @brief Selects the CoreAudio volume address supported by the output device.
 * @param device Native device used by the operation.
 * @return The address of the requested CoreAudio property.
 */
AudioObjectPropertyAddress VolumeAddress(AudioDeviceID device) {
    AudioObjectPropertyAddress address{
        kAudioDevicePropertyVolumeScalar,
        kAudioDevicePropertyScopeOutput,
        kAudioObjectPropertyElementMain};
    if (!AudioObjectHasProperty(device, &address)) {
        address.mSelector = kAudioHardwareServiceDeviceProperty_VirtualMainVolume;
    }
    return address;
}

constexpr AudioObjectPropertyAddress mute_address{
    kAudioDevicePropertyMute,
    kAudioDevicePropertyScopeOutput,
    kAudioObjectPropertyElementMain};

/**
 * @brief Reads available volume and mute properties for the current output.
 * @return Output audio state or an error obtaining it.
 */
Result<AudioStatus> MacAudio() {
    @autoreleasepool {
        const auto device = DefaultAudioOutput();
        if (device == kAudioObjectUnknown) {
            return Unavailable("No macOS default audio output");
        }
        AudioStatus status;
        Float32     level;
        if (AudioProperty(device, VolumeAddress(device), level) && level >= 0 && level <= 1) {
            status.volume_percent_ = ValidPercent(std::lround(level * 100));
        }
        UInt32 mute;
        if (AudioProperty(device, mute_address, mute)) {
            status.muted_ = mute != 0;
        }
        const AudioObjectPropertyAddress name_address{
            kAudioObjectPropertyName,
            kAudioObjectPropertyScopeGlobal,
            kAudioObjectPropertyElementMain};
        CFStringRef name = nullptr;
        if (AudioProperty(device, name_address, name) && name) {
            NSString* label = CFBridgingRelease(name);
            if (label.UTF8String) {
                status.output_ = label.UTF8String;
            }
        }
        return status;
    }
}

/**
 * @brief Checks whether the native volume or mute property permits writes.
 * @param device Native device used by the operation.
 * @param address Address or selector of the native property to access.
 * @return True when the native volume or mute property permits writes.
 */
bool AudioWritable(AudioDeviceID device, const AudioObjectPropertyAddress& address) {
    Boolean writable = false;
    return AudioObjectIsPropertySettable(device, &address, &writable) == noErr && writable;
}

/**
 * @brief Applies a validated value to the chosen CoreAudio property.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
template <typename T>
ActionResult SetAudio(AudioDeviceID device, const AudioObjectPropertyAddress& address, T value) {
    if (device == kAudioObjectUnknown) {
        return Unavailable("No macOS default audio output");
    }
    if (!AudioWritable(device, address)) {
        return Unsupported();
    }
    const auto status =
        AudioObjectSetPropertyData(device, &address, 0, nullptr, sizeof(value), &value);
    if (status != noErr) {
        return Error{
            ErrorCode::SYSTEM_ERROR,
            "Core Audio rejected the change (" + std::to_string(status) + ")"};
    }
    return std::monostate{};
}

/**
 * @brief Converts a percentage to the CoreAudio output volume scalar.
 * @param percent Volume level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult MacSetVolume(int percent) {
    const auto device = DefaultAudioOutput();
    if (device == kAudioObjectUnknown) {
        return Unavailable("No macOS default audio output");
    }
    return SetAudio(device, VolumeAddress(device), static_cast<Float32>(percent) / 100);
}

/**
 * @brief Writes the boolean mute state to the current output device.
 * @param muted Whether the output should be muted.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult MacSetMute(bool muted) {
    return SetAudio(DefaultAudioOutput(), mute_address, static_cast<UInt32>(muted));
}

struct DisplayService {
    io_service_t service_ = IO_OBJECT_NULL;
    float        level_   = 0;

    /**
     * @brief Releases the IOKit display service retained while reading brightness.
     */
    ~DisplayService() {
        if (service_ != IO_OBJECT_NULL) {
            IOObjectRelease(service_);
        }
    }
};

/**
 * @brief Finds the main display service exposing the public IOKit brightness parameter.
 * @param result Completed operation result passed to the consumer.
 */
void ReadMacDisplay(DisplayService& result) {
    io_iterator_t iterator = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(
            MACH_PORT_NULL, IOServiceMatching("IODisplayConnect"), &iterator) != KERN_SUCCESS) {
        return;
    }
    while (const auto service = IOIteratorNext(iterator)) {
        float level = 0;
        if (IODisplayGetFloatParameter(service, 0, CFSTR(kIODisplayBrightnessKey), &level) ==
                kIOReturnSuccess &&
            level >= 0 && level <= 1) {
            result.service_ = service;
            result.level_   = level;
            break;
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(iterator);
}

/**
 * @brief Reads brightness from a supported IOKit display service.
 * @return Display state or an error obtaining it.
 */
Result<DisplayStatus> MacDisplay() {
    DisplayService display;
    ReadMacDisplay(display);
    if (!display.service_) {
        return Unavailable("No macOS display exposes the public IOKit brightness property");
    }
    io_name_t                  name{};
    std::optional<std::string> label;
    if (IORegistryEntryGetName(display.service_, name) == KERN_SUCCESS) {
        label = name;
    }
    return DisplayStatus{ValidPercent(std::lround(display.level_ * 100)), std::move(label), false};
}

/**
 * @brief Writes brightness through the selected display service.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult MacSetBrightness(int percent) {
    DisplayService display;
    ReadMacDisplay(display);
    if (!display.service_) {
        return Unavailable("No macOS display exposes the public IOKit brightness property");
    }
    const auto status = IODisplaySetFloatParameter(
        display.service_, 0, CFSTR(kIODisplayBrightnessKey), percent / 100.0f);
    if (status != kIOReturnSuccess) {
        return Error{
            status == kIOReturnNotPrivileged ? ErrorCode::PERMISSION_DENIED
                                             : ErrorCode::UNAVAILABLE,
            "The macOS display rejected the requested brightness"};
    }
    return std::monostate{};
}

/**
 * @brief Checks the native properties and permissions for the requested control.
 * @param control Native system control to check or invoke.
 * @return Current service availability, including permission or support limits.
 */
Availability MacControl(SystemControl control) {
    if (control == SystemControl::REQUEST_POINTER_ACCESS) {
        return NativePointerObservationSource() == ObservationSource::SAMPLED
                   ? Availability::AUTHORIZATION_REQUIRED
                   : Availability::AVAILABLE;
    }
    if (control == SystemControl::REQUEST_BLUETOOTH_ACCESS) {
        return AppleBluetoothAccess();
    }
    if (control == SystemControl::BRIGHTNESS) {
        return std::holds_alternative<DisplayStatus>(MacDisplay()) ? Availability::AVAILABLE
                                                                   : Availability::UNAVAILABLE;
    }
    if (control != SystemControl::OUTPUT_MUTE && control != SystemControl::OUTPUT_VOLUME) {
        return Availability::UNSUPPORTED;
    }
    const auto device = DefaultAudioOutput();
    if (device == kAudioObjectUnknown) {
        return Availability::UNAVAILABLE;
    }
    return AudioWritable(
               device, control == SystemControl::OUTPUT_MUTE ? mute_address : VolumeAddress(device))
               ? Availability::AVAILABLE
               : Availability::UNSUPPORTED;
}

/**
 * @brief Reads the current CoreWLAN link and signal metrics exposed to the host.
 * @return Local Wi-Fi link information or an error obtaining it.
 */
Result<WifiStatus> MacWifi() {
    @autoreleasepool {
        CWInterface* interface = CWWiFiClient.sharedWiFiClient.interface;
        if (!interface) {
            return Unavailable("No macOS Wi-Fi interface");
        }
        WifiStatus status;
        status.enabled_ = interface.powerOn;
        const auto rssi = interface.rssiValue;
        NSString*  ssid = interface.ssid;
        if (rssi != 0) {
            status.rssi_dbm_ = static_cast<int>(rssi);
        }
        if (ssid.UTF8String) {
            status.ssid_ = ssid.UTF8String;
        }
        if (status.rssi_dbm_ || status.ssid_) {
            status.connected_ = true;
        } else if (!*status.enabled_) {
            status.connected_ = false;
        }
        const auto rate = interface.transmitRate;
        if (rate > 0) {
            status.tx_rate_mbps_ = rate;
        }
        return status;
    }
}

/**
 * @brief Describes which macOS topics also require periodic sampling.
 * @param topic System status topic to inspect or observe.
 * @return The preferred event source before native registration.
 */
ObservationSource MacObservationSource(StatusTopic topic) {
    if (topic == StatusTopic::CLIPBOARD) {
        return ObservationSource::SAMPLED;
    }
    if (topic == StatusTopic::POINTER) {
        return NativePointerObservationSource();
    }
    return topic == StatusTopic::TRASH ? ObservationSource::NATIVE
                                       : ObservationSource::NATIVE_AND_SAMPLED;
}

/**
 * @brief Selects the native observer for the requested macOS topic.
 * @param topic System status topic to inspect or observe.
 * @param signal Callback that wakes the owning event worker.
 * @return Native registration with its owning lifetime token, or an empty token.
 */
NativeObservation MacObserve(StatusTopic topic, SignalStatus signal) {
    @autoreleasepool {
        switch (topic) {
    case StatusTopic::NETWORK_INTERFACES: return ObserveAppleNetworkInterfaces(std::move(signal));
        case StatusTopic::TRASH: return ObserveMacTrash(std::move(signal));
        case StatusTopic::POWER: return ObserveMacPower(std::move(signal));
        case StatusTopic::CLOCK: return ObserveAppleClock(std::move(signal));
        case StatusTopic::AUDIO: return ObserveMacAudio(std::move(signal));
        case StatusTopic::BLUETOOTH:
            return {
                ObservationSource::NATIVE_AND_SAMPLED,
                ListenForStatusSignals(topic, std::move(signal))};
        case StatusTopic::WIFI:          return ObserveMacWifi(std::move(signal));
        case StatusTopic::DISPLAY:       return ObserveMacDisplay(std::move(signal));
        case StatusTopic::CALENDAR:      return ObserveAppleCalendar(std::move(signal));
        case StatusTopic::POINTER:       return ObserveNativePointer(std::move(signal));
        case StatusTopic::USB:           return ObserveNativeUsb(std::move(signal));
        case StatusTopic::AUDIO_DEVICES: return ObserveNativeAudioDevices(std::move(signal));
        case StatusTopic::CAMERAS: return ObserveAppleCameras(std::move(signal));
        case StatusTopic::INPUT_DEVICES: return ObserveAppleInputDevices(std::move(signal));
        case StatusTopic::INPUT_METHOD: return ObserveMacInputMethod(std::move(signal));
        case StatusTopic::CLIPBOARD:     return {};
        }
        return {};
    }
}

}  // namespace

/**
 * @brief Returns the output currently selected by CoreAudio.
 * @return The current CoreAudio output device or an unknown device ID.
 */
AudioDeviceID MacDefaultAudioOutput() {
    return DefaultAudioOutput();
}

/**
 * @brief Selects the CoreAudio volume property exposed by the output device.
 * @param device CoreAudio output device whose volume properties are inspected.
 * @return CoreAudio address chosen for the output’s available volume property.
 */
AudioObjectPropertyAddress MacVolumeAddress(AudioDeviceID device) {
    return VolumeAddress(device);
}

/**
 * @brief Returns the CoreAudio mute property address for the output scope.
 * @return CoreAudio address for the output mute property.
 */
AudioObjectPropertyAddress MacMuteAddress() {
    return mute_address;
}

/**
 * @brief Prompts for macOS Input Monitoring only when explicitly requested by the caller.
 * @return Success if listen-only pointer observation is authorized.
 */
ActionResult MacRequestPointerAccess() {
    if (!NSThread.isMainThread) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "Request macOS pointer access on the main thread"};
    }
    if (@available(macOS 10.15, *)) {
        if (!CGPreflightListenEventAccess() && !CGRequestListenEventAccess()) {
            return Error{
                ErrorCode::PERMISSION_DENIED, "macOS Input Monitoring permission is required"};
        }
    }
    return std::monostate{};
}

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .trash_                    = MacTrash,
        .power_                    = MacPower,
        .clock_                    = AppleClockStatus,
        .bluetooth_                = AppleBluetoothStatus,
        .audio_                    = MacAudio,
        .wifi_                     = MacWifi,
        .display_                  = MacDisplay,
        .control_                  = MacControl,
        .request_bluetooth_access_ = RequestAppleBluetoothAccess,
        .set_volume_               = MacSetVolume,
        .set_mute_                 = MacSetMute,
        .set_brightness_           = MacSetBrightness,
        .calendar_                 = AppleCalendarStatus,
        .pointer_                  = ReadNativePointerPosition,
        .request_pointer_access_   = MacRequestPointerAccess,
        .status_source_            = MacObservationSource,
        .observe_                  = MacObserve,
        .clipboard_                = ReadNativeClipboardStatus,
        .read_clipboard_           = ReadNativeClipboardText,
        .write_clipboard_          = WriteNativeClipboardText,
        .usb_                      = ReadNativeUsbStatus,
        .audio_devices_            = ReadNativeAudioDevices,
        .supports_status_          = SupportsAppleCameraStatus,
        .cameras_                  = ReadNativeCameras,
        .input_devices_            = ReadNativeInputDevices,
        .network_interfaces_ = NativeNetworkInterfaceReader(),
        .input_method_ = ReadMacInputMethod};
    return adapter;
}

}  // namespace XOS::Platform::Internal
