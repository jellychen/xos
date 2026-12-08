/**
 * @file status.cc
 * @brief Reads HarmonyOS battery and time and selects native event sources.
 */

#include "../../posix-status.h"
#include "../../status-internal.h"
#include "bluetooth.h"
#include "observation.h"

#include <dlfcn.h>

namespace XOS::Platform::Internal {
namespace {

class BatteryApi {
public:

    /**
     * @brief Resolves battery information symbols available in the current HarmonyOS runtime.
     */
    BatteryApi() {
        if (library_) {
            capacity_ = reinterpret_cast<Read>(dlsym(library_, "OH_BatteryInfo_GetCapacity"));
            plugged_  = reinterpret_cast<Read>(dlsym(library_, "OH_BatteryInfo_GetPluggedType"));
        }
    }

    using Read      = std::int32_t (*)();
    void* library_  = dlopen("libohbattery_info.so", RTLD_NOW | RTLD_LOCAL);
    Read  capacity_ = nullptr;
    Read  plugged_  = nullptr;
};

/**
 * @brief Resolves battery support without reading the current battery state.
 * @return Optional capacity and charger-type functions for the current OS.
 */
const BatteryApi& BatteryInfoApi() {
    // Battery reads on detached workers may continue during static destruction.
    static const auto* const api = new BatteryApi;
    return *api;
}

/**
 * @brief Reads battery capacity and charger type from the available native entry points.
 * @return The battery and power snapshot or the provider error.
 */
Result<PowerStatus> HarmonyPower() {
    const auto& api = BatteryInfoApi();
    if (!api.capacity_ && !api.plugged_) {
        return Unsupported();
    }
    PowerStatus power;
    if (api.capacity_) {
        power.battery_percent_ = ValidPercent(api.capacity_());
        if (power.battery_percent_) {
            power.battery_present_ = true;
        }
    }
    if (api.plugged_) {
        // BatteryInfo_BatteryPluggedType from the HarmonyOS NDK.
        switch (api.plugged_()) {
        case 0:
            power.external_power_ = false;
            power.source_         = PowerSource::BATTERY;
            break;
        case 1:
            power.external_power_ = true;
            power.source_         = PowerSource::AC;
            break;
        case 2:
            power.external_power_ = true;
            power.source_         = PowerSource::USB;
            break;
        case 3:
            power.external_power_ = true;
            power.source_         = PowerSource::WIRELESS;
            break;
        default: break;
        }
    }
    return power;
}

/**
 * @brief Reports implemented system controls independently of status read access.
 * @param control Control capability to inspect.
 * @return Available for a supported pasteboard writer and unsupported otherwise.
 */
Availability HarmonyControl(SystemControl control) {
    if (control == SystemControl::ENABLE_BLUETOOTH || control == SystemControl::DISABLE_BLUETOOTH) {
        return HarmonyBluetoothControl();
    }
    return control == SystemControl::CLIPBOARD_TEXT && HasHarmonyClipboardWriter()
               ? Availability::AVAILABLE
               : Availability::UNSUPPORTED;
}

/**
 * @brief Reports which HarmonyOS native notifications are available at runtime.
 * @param topic System status topic to inspect or observe.
 * @return The preferred event source before native registration.
 */
ObservationSource HarmonyObservationSource(StatusTopic topic) {
    switch (topic) {
    case StatusTopic::BLUETOOTH: return HarmonyBluetoothSource();
    case StatusTopic::POWER:
    case StatusTopic::USB:
    case StatusTopic::CLOCK:
        return HasHarmonyCommonEvents() ? ObservationSource::NATIVE_AND_SAMPLED
                                        : ObservationSource::SAMPLED;
    case StatusTopic::AUDIO:
        return HasHarmonyAudioEvents() ? ObservationSource::NATIVE_AND_SAMPLED
                                       : ObservationSource::SAMPLED;
    case StatusTopic::CAMERAS:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::AUDIO_DEVICES:
    case StatusTopic::CLIPBOARD:     return ObservationSource::NATIVE_AND_SAMPLED;
    default:                         return ObservationSource::SAMPLED;
    }
}

/**
 * @brief Routes the topic to the native AudioKit or CommonEvent adapter.
 * @param topic System status topic to inspect or observe.
 * @param signal Callback that wakes the owning event worker.
 * @return Native registration with its owning lifetime token, or an empty token.
 */
NativeObservation ObserveHarmonyStatus(StatusTopic topic, SignalStatus signal) {
    if (topic == StatusTopic::BLUETOOTH) {
        return ObserveHarmonyBluetooth(std::move(signal));
    }
    if (topic == StatusTopic::AUDIO) {
        return ObserveHarmonyAudio(std::move(signal));
    }
    if (topic == StatusTopic::AUDIO_DEVICES) {
        return ObserveNativeAudioDevices(std::move(signal));
    }
    if (topic == StatusTopic::CAMERAS) {
        return ObserveHarmonyCameras(std::move(signal));
    }
    if (topic == StatusTopic::INPUT_DEVICES) {
        return ObserveHarmonyInputDevices(std::move(signal));
    }
    if (topic == StatusTopic::CLIPBOARD) {
        return ObserveNativeClipboard(std::move(signal));
    }
    if ((topic != StatusTopic::POWER && topic != StatusTopic::CLOCK && topic != StatusTopic::USB) ||
        !HasHarmonyCommonEvents()) {
        return {};
    }
    return ObserveHarmonyCommonEvents(topic, std::move(signal));
}

}  // namespace

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .power_ = BatteryInfoApi().capacity_ || BatteryInfoApi().plugged_ ? HarmonyPower : nullptr,
        .clock_ = PosixClockStatus,
        .bluetooth_       = ReadHarmonyBluetooth,
        .audio_           = HasHarmonyAudioReader() ? HarmonyAudio : nullptr,
        .control_         = HarmonyControl,
        .set_bluetooth_   = SetHarmonyBluetooth,
        .status_source_   = HarmonyObservationSource,
        .observe_         = ObserveHarmonyStatus,
        .clipboard_       = HasHarmonyClipboardReader() ? ReadNativeClipboardStatus : nullptr,
        .read_clipboard_  = ReadNativeClipboardText,
        .write_clipboard_ = HasHarmonyClipboardWriter() ? WriteNativeClipboardText : nullptr,
        .usb_             = HasHarmonyUsbReader() ? ReadNativeUsbStatus : nullptr,
        .audio_devices_   = HasHarmonyAudioDevicesReader() ? ReadNativeAudioDevices : nullptr,
        .supports_status_ =
            [](StatusTopic topic) {
                return topic != StatusTopic::BLUETOOTH || HasHarmonyBluetoothReader();
            },
        .cameras_            = HasHarmonyCameraReader() ? ReadNativeCameras : nullptr,
        .input_devices_      = HasHarmonyInputReader() ? ReadNativeInputDevices : nullptr,
        .network_interfaces_ = NativeNetworkInterfaceReader()};
    return adapter;
}

}  // namespace XOS::Platform::Internal
