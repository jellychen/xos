/**
 * @file status.cc
 * @brief Reads Windows system state and selects its native event sources.
 */

#include "../../status-internal.h"
#include "../../pointer-internal.h"
#include "input-method.h"
#include "observation.h"
#include "status-error.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#if defined(_MSC_VER) && __has_include(<winrt/Windows.Devices.Radios.h>)
#define NXR_WINDOWS_RADIOS
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <future>
#endif

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Reads the desktop Recycle Bin through the Windows Shell.
 * @return Trash status for the visible scope or an error obtaining it.
 */
Result<TrashStatus> WindowsTrash() {
    SHQUERYRBINFO info{};
    info.cbSize       = sizeof(info);
    const auto status = SHQueryRecycleBinW(L"", &info);
    if (FAILED(status) || info.i64NumItems < 0 || info.i64Size < 0) {
        return WindowsStatusError(static_cast<DWORD>(status));
    }
    return TrashStatus{
        info.i64NumItems ? TrashState::NON_EMPTY : TrashState::EMPTY,
        TrashScope::DESKTOP_USER,
        static_cast<std::uint64_t>(info.i64NumItems),
        static_cast<std::uint64_t>(info.i64Size)};
}

/**
 * @brief Reads native battery, external power and battery saver values.
 * @return The battery and power snapshot or the provider error.
 */
Result<PowerStatus> WindowsPower() {
    SYSTEM_POWER_STATUS info{};
    if (!GetSystemPowerStatus(&info)) {
        return WindowsStatusError(GetLastError());
    }
    PowerStatus power;
    if (info.ACLineStatus <= 1) {
        power.external_power_ = info.ACLineStatus == 1;
        power.source_         = info.ACLineStatus == 1 ? PowerSource::AC : PowerSource::BATTERY;
    }
    if (info.BatteryFlag != 255) {
        power.battery_present_ = (info.BatteryFlag & 128) == 0;
    }
    if (power.battery_present_ != false) {
        power.battery_percent_ = ValidPercent(info.BatteryLifePercent);
        if (info.BatteryFlag != 255) {
            if ((info.BatteryFlag & 8) != 0) {
                power.charging_ = ChargeState::CHARGING;
            } else if (power.external_power_ == false) {
                power.charging_ = ChargeState::DISCHARGING;
            } else if (power.external_power_ == true) {
                power.charging_ =
                    power.battery_percent_ == 100 ? ChargeState::FULL : ChargeState::NOT_CHARGING;
            }
        }
    } else if (power.source_ == PowerSource::BATTERY) {
        power.source_ = PowerSource::UNKNOWN;
    }
    if (info.BatteryLifeTime != static_cast<DWORD>(-1)) {
        power.remaining_ = std::chrono::seconds(info.BatteryLifeTime);
    }
    if (info.SystemStatusFlag <= 1) {
        power.battery_saver_ = info.SystemStatusFlag != 0;
    }
    return power;
}

/**
 * @brief Converts Windows time-zone data to a local UTC offset and identifier.
 * @param clock Clock snapshot to enrich with native time-zone information.
 */
void WindowsClock(ClockStatus& clock) {
    DYNAMIC_TIME_ZONE_INFORMATION timezone{};
    const DWORD                   mode = GetDynamicTimeZoneInformation(&timezone);
    if (mode == TIME_ZONE_ID_INVALID) {
        return;
    }
    auto name = WindowsStatusUtf8(timezone.TimeZoneKeyName);
    if (!name.empty()) {
        clock.time_zone_ = std::move(name);
    }
    LONG bias = timezone.Bias;
    if (mode == TIME_ZONE_ID_STANDARD) {
        bias += timezone.StandardBias;
    } else if (mode == TIME_ZONE_ID_DAYLIGHT) {
        bias += timezone.DaylightBias;
    }
    clock.utc_offset_ = std::chrono::minutes(-bias);
}

#ifdef NXR_WINDOWS_RADIOS
/**
 * @brief Detects architecture emulation, where WinRT radio enumeration can return no entries.
 * @return True when the current process runs under Windows architecture emulation.
 */
bool IsTranslatedRadioProcess() {
    using QueryMachine = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    const auto query   = reinterpret_cast<QueryMachine>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2"));
    if (query) {
        USHORT process = IMAGE_FILE_MACHINE_UNKNOWN;
        USHORT native  = IMAGE_FILE_MACHINE_UNKNOWN;
        return query(GetCurrentProcess(), &process, &native) &&
               process != IMAGE_FILE_MACHINE_UNKNOWN;
    }
    BOOL translated = FALSE;
    return IsWow64Process(GetCurrentProcess(), &translated) && translated;
}

/**
 * @brief Runs a WinRT radio operation on an initialized background apartment.
 * @tparam T Successful result type returned by the operation.
 * @param operation Invoked for the first Bluetooth radio in the system inventory.
 * @param absent Result to report when no Bluetooth radio was found.
 * @return The operation result, confirmed absence, or a platform error.
 */
template <class T>
Result<T> WithBluetoothRadio(auto operation, Result<T> absent) {
    try {
        return std::async(
                   std::launch::async,
                   [operation, absent = std::move(absent)]() mutable -> Result<T> {
                       try {
                           winrt::init_apartment(winrt::apartment_type::multi_threaded);
                           struct Apartment {
                               ~Apartment() {
                                   winrt::uninit_apartment();
                               }
                           } apartment;
                           using namespace winrt::Windows::Devices::Radios;
                           for (const auto& radio : Radio::GetRadiosAsync().get()) {
                               if (radio.Kind() == RadioKind::Bluetooth) {
                                   return operation(radio);
                               }
                           }
                           if (IsTranslatedRadioProcess()) {
                               return Unsupported();
                           }
                           return std::move(absent);
                       } catch (const winrt::hresult_error& error) {
                           return WindowsStatusError(static_cast<DWORD>(error.code().value));
                       }
                   })
            .get();
    } catch (const std::system_error& error) {
        return Error{ErrorCode::SYSTEM_ERROR, error.what()};
    }
}

/**
 * @brief Reads the native Bluetooth radio state and its reported name.
 * @return Adapter snapshot or a platform error.
 */
Result<BluetoothStatus> WindowsBluetooth() {
    using namespace winrt::Windows::Devices::Radios;
    return WithBluetoothRadio<BluetoothStatus>(
        [](const Radio& radio) -> Result<BluetoothStatus> {
            BluetoothState state = BluetoothState::UNKNOWN;
            switch (radio.State()) {
            case RadioState::On:       state = BluetoothState::ON; break;
            case RadioState::Off:      state = BluetoothState::OFF; break;
            case RadioState::Disabled: state = BluetoothState::UNAVAILABLE; break;
            default:                   break;
            }
            return BluetoothStatus{state, winrt::to_string(radio.Name())};
        },
        BluetoothStatus{BluetoothState::NOT_PRESENT, {}});
}

/**
 * @brief Requests the specified power state for a local Bluetooth radio.
 * @param enabled True to request power on, false to request power off.
 * @return Whether the system accepted the request, or a portable error.
 */
ActionResult WindowsSetBluetooth(bool enabled) {
    using namespace winrt::Windows::Devices::Radios;
    return WithBluetoothRadio<std::monostate>(
        [enabled](const Radio& radio) -> ActionResult {
            const auto target = enabled ? RadioState::On : RadioState::Off;
            if (radio.State() == target) {
                return std::monostate{};
            }
            switch (radio.SetStateAsync(target).get()) {
            case RadioAccessStatus::Allowed: return std::monostate{};
            case RadioAccessStatus::DeniedByUser:
            case RadioAccessStatus::DeniedBySystem:
                return Error{
                    ErrorCode::PERMISSION_DENIED, "Windows denied access to the Bluetooth radio"};
            default: return Unavailable("Windows could not change Bluetooth power");
            }
        },
        Unavailable("No Windows Bluetooth radio"));
}
#endif

/**
 * @brief Checks the native provider supporting the chosen control.
 * @param control Native system control to check or invoke.
 * @return Current service availability, including permission or support limits.
 */
Availability WindowsControl(SystemControl control) {
    switch (control) {
    case SystemControl::OUTPUT_VOLUME:
    case SystemControl::OUTPUT_MUTE:   {
        const auto  result = WindowsAudio();
        const auto* error  = std::get_if<Error>(&result);
        return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
    }
    case SystemControl::BRIGHTNESS: return WindowsBrightnessControl();
#ifdef NXR_WINDOWS_RADIOS
    case SystemControl::ENABLE_BLUETOOTH:
    case SystemControl::DISABLE_BLUETOOTH: {
        const auto result = WindowsBluetooth();
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        switch (std::get<BluetoothStatus>(result).state_) {
        case BluetoothState::NOT_PRESENT:
        case BluetoothState::UNAVAILABLE: return Availability::UNAVAILABLE;
        default:                          return Availability::AVAILABLE;
        }
    }
#endif
    default: return Availability::UNSUPPORTED;
    }
}

/**
 * @brief Reports which Windows status topics use native notifications with sampling.
 * @param topic System status topic to inspect or observe.
 * @return The preferred event source before native registration.
 */
ObservationSource WindowsObservationSource(StatusTopic topic) {
    switch (topic) {
    case StatusTopic::POINTER: return NativePointerObservationSource();
    case StatusTopic::TRASH:
    case StatusTopic::POWER:
    case StatusTopic::CLOCK:
    case StatusTopic::AUDIO:
    case StatusTopic::WIFI:
    case StatusTopic::NETWORK_INTERFACES:
    case StatusTopic::DISPLAY:
    case StatusTopic::CLIPBOARD:
    case StatusTopic::CAMERAS:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::INPUT_METHOD:
    case StatusTopic::USB:
    case StatusTopic::AUDIO_DEVICES:
#ifdef NXR_WINDOWS_RADIOS
    case StatusTopic::BLUETOOTH:
#endif
        return ObservationSource::NATIVE_AND_SAMPLED;
    default: return ObservationSource::SAMPLED;
    }
}

/**
 * @brief Selects the Windows message, WLAN, WinRT, WASAPI or WMI observer for the topic.
 * @param topic System status topic to inspect or observe.
 * @param signal Callback that wakes the owning event worker.
 * @return Native registration with its owning lifetime token, or an empty token.
 */
NativeObservation WindowsObserve(StatusTopic topic, SignalStatus signal) {
    switch (topic) {
    case StatusTopic::POINTER:       return ObserveNativePointer(std::move(signal));
    case StatusTopic::TRASH:
    case StatusTopic::POWER:
    case StatusTopic::CLIPBOARD:
    case StatusTopic::CAMERAS:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::USB:
    case StatusTopic::CLOCK:         return ObserveWindowsMessages(topic, std::move(signal));
    case StatusTopic::DISPLAY:       return ObserveWindowsBrightness(std::move(signal));
    case StatusTopic::AUDIO:         return ObserveWindowsAudio(std::move(signal));
    case StatusTopic::AUDIO_DEVICES: return ObserveWindowsAudio(std::move(signal));
    case StatusTopic::WIFI:          return ObserveWindowsWifi(std::move(signal));
    case StatusTopic::NETWORK_INTERFACES: return ObserveWindowsNetworkInterfaces(std::move(signal));
    case StatusTopic::INPUT_METHOD: return ObserveWindowsInputMethod(std::move(signal));
#ifdef NXR_WINDOWS_RADIOS
    case StatusTopic::BLUETOOTH: return ObserveWindowsRadio(std::move(signal));
#endif
    default: return {};
    }
}

}  // namespace

/**
 * @brief Copies native Windows status text into a UTF-8 string.
 * @param value Null-terminated Unicode text received from Win32.
 * @return The UTF-8 copy or an empty string if conversion fails.
 */
std::string WindowsStatusUtf8(const wchar_t* value) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (size < 2) {
        return {};
    }
    std::string text(size, '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, value, -1, text.data(), size, nullptr, nullptr)) {
        return {};
    }
    text.pop_back();
    return text;
}

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .trash_ = WindowsTrash,
        .power_ = WindowsPower,
        .clock_ = WindowsClock,
#ifdef NXR_WINDOWS_RADIOS
        .bluetooth_ = WindowsBluetooth,
#endif
        .audio_   = WindowsAudio,
        .wifi_    = WindowsWifi,
        .display_ = WindowsDisplay,
        .control_ = WindowsControl,
#ifdef NXR_WINDOWS_RADIOS
        .set_bluetooth_ = WindowsSetBluetooth,
#endif
        .set_volume_      = WindowsSetVolume,
        .set_mute_        = WindowsSetMute,
        .set_brightness_  = WindowsSetBrightness,
        .pointer_         = ReadNativePointerPosition,
        .status_source_   = WindowsObservationSource,
        .observe_         = WindowsObserve,
        .clipboard_       = ReadNativeClipboardStatus,
        .read_clipboard_  = ReadNativeClipboardText,
        .write_clipboard_ = WriteNativeClipboardText,
        .usb_             = ReadNativeUsbStatus,
        .audio_devices_   = ReadNativeAudioDevices,
        .supports_status_ = [](StatusTopic topic) {
            return topic != StatusTopic::INPUT_METHOD || HasWindowsInputMethodProvider();
        },
        .cameras_         = ReadNativeCameras,
        .input_devices_   = ReadNativeInputDevices,
        .network_interfaces_ = NativeNetworkInterfaceReader(),
        .input_method_        = ReadWindowsInputMethod};
    return adapter;
}

}  // namespace XOS::Platform::Internal
