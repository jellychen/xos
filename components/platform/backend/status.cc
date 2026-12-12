/**
 * @file status.cc
 * @brief Reads unified system status and dispatches changes on subscription workers.
 */

#include "status-internal.h"

#include <algorithm>
#include <tuple>

namespace XOS::Platform {
namespace {

using namespace Internal;

/**
 * @brief Wraps a concrete snapshot in the shared status variant while preserving any error.
 * @return A typed status snapshot or a portable system error.
 */
template <class T>
Result<StatusValue> AsStatus(Result<T> status) {
    if (auto* value = std::get_if<T>(&status)) {
        return StatusValue(std::move(*value));
    }
    return std::get<Error>(std::move(status));
}

/**
 * @brief Captures wall time and lets the native adapter add time-zone information.
 * @return The current UTC snapshot and any available local time-zone information.
 */
ClockStatus ReadClock() {
    const ClockStatus clock{std::chrono::system_clock::now(), std::nullopt, std::nullopt};
    if (const auto reader = NativeStatusAdapter().clock_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            auto localized = clock;
            reader(localized);
            return localized;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            // The wall clock remains available if its optional platform metadata fails.
        }
#endif
    }
    return clock;
}

/**
 * @brief Reads a USB inventory and orders it independently of the provider's enumeration order.
 * @return Normalized USB devices or an observation error.
 */
Result<UsbStatus> ReadUsbStatus() {
    auto result = InvokeNative(NativeStatusAdapter().usb_);
    if (auto* snapshot = std::get_if<UsbStatus>(&result)) {
        std::sort(
            snapshot->devices_.begin(), snapshot->devices_.end(), [](const auto& a, const auto& b) {
                return a.id_ < b.id_;
            });
    }
    return result;
}

}  // namespace

/**
 * @brief Reads a status snapshot using the selected platform adapter.
 * @param topic System state to read.
 * @return Requested snapshot or an error if the platform cannot provide it.
 */
Result<StatusValue> Internal::ReadStatusTopic(StatusTopic topic) {
    const auto& adapter = NativeStatusAdapter();
    switch (topic) {
    case StatusTopic::TRASH:        return AsStatus(InvokeNative(adapter.trash_));
    case StatusTopic::POWER:        return AsStatus(InvokeNative(adapter.power_));
    case StatusTopic::CLOCK:        return StatusValue(ReadClock());
    case StatusTopic::BLUETOOTH:    return AsStatus(InvokeNative(adapter.bluetooth_));
    case StatusTopic::AUDIO:        return AsStatus(InvokeNative(adapter.audio_));
    case StatusTopic::WIFI:         return AsStatus(InvokeNative(adapter.wifi_));
    case StatusTopic::DISPLAY:      return AsStatus(InvokeNative(adapter.display_));
    case StatusTopic::CALENDAR:     return AsStatus(InvokeNative(adapter.calendar_));
    case StatusTopic::POINTER:      return AsStatus(InvokeNative(adapter.pointer_));
    case StatusTopic::CLIPBOARD:    return AsStatus(InvokeNative(adapter.clipboard_));
    case StatusTopic::INPUT_METHOD: return AsStatus(InvokeNative(adapter.input_method_));
    case StatusTopic::USB:          return AsStatus(ReadUsbStatus());
    case StatusTopic::CAMERAS:      {
        auto result = InvokeNative(adapter.cameras_);
        if (auto* snapshot = std::get_if<CameraStatus>(&result)) {
            auto& ids = snapshot->device_ids_;
            std::sort(ids.begin(), ids.end());
            ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        }
        return AsStatus(std::move(result));
    }
    case StatusTopic::NETWORK_INTERFACES: {
        auto result = InvokeNative(adapter.network_interfaces_);
        if (auto* snapshot = std::get_if<NetworkInterfacesStatus>(&result)) {
            // Enumeration order can change independently of interface or address state.
            auto& interfaces = snapshot->interfaces_;
            for (auto& interface : interfaces) {
                auto& addresses = interface.addresses_;
                std::sort(
                    addresses.begin(), addresses.end(), [](const auto& first, const auto& second) {
                        return std::tie(
                                   first.family_,
                                   first.address_,
                                   first.scope_id_,
                                   first.prefix_length_) <
                               std::tie(
                                   second.family_,
                                   second.address_,
                                   second.scope_id_,
                                   second.prefix_length_);
                    });
                addresses.erase(std::unique(addresses.begin(), addresses.end()), addresses.end());
            }
            std::sort(
                interfaces.begin(), interfaces.end(), [](const auto& first, const auto& second) {
                    return first.id_ < second.id_;
                });
        }
        return AsStatus(std::move(result));
    }
    case StatusTopic::INPUT_DEVICES: {
        auto result = InvokeNative(adapter.input_devices_);
        if (auto* snapshot = std::get_if<InputDevicesStatus>(&result)) {
            auto& devices = snapshot->devices_;
            std::sort(devices.begin(), devices.end(), [](const auto& first, const auto& second) {
                return std::tie(first.kind_, first.id_, first.name_) <
                       std::tie(second.kind_, second.id_, second.name_);
            });
        }
        return AsStatus(std::move(result));
    }
    case StatusTopic::AUDIO_DEVICES: {
        auto result = InvokeNative(adapter.audio_devices_);
        if (auto* snapshot = std::get_if<AudioDevicesStatus>(&result)) {
            std::sort(
                snapshot->devices_.begin(),
                snapshot->devices_.end(),
                [](const auto& a, const auto& b) { return a.id_ < b.id_; });
        }
        return AsStatus(std::move(result));
    }
    }
    return Error{ErrorCode::INVALID_ARGUMENT, "Unknown system status topic"};
}

/**
 * @brief Checks whether the adapter implements a reader for a topic.
 * @param topic System state to check.
 * @return True when a reader is installed.
 */
bool Internal::HasStatusReader(StatusTopic topic) {
    const auto& adapter = NativeStatusAdapter();
    switch (topic) {
    case StatusTopic::TRASH:              return adapter.trash_ != nullptr;
    case StatusTopic::POWER:              return adapter.power_ != nullptr;
    case StatusTopic::CLOCK:              return true;
    case StatusTopic::BLUETOOTH:          return adapter.bluetooth_ != nullptr;
    case StatusTopic::AUDIO:              return adapter.audio_ != nullptr;
    case StatusTopic::WIFI:               return adapter.wifi_ != nullptr;
    case StatusTopic::DISPLAY:            return adapter.display_ != nullptr;
    case StatusTopic::CALENDAR:           return adapter.calendar_ != nullptr;
    case StatusTopic::POINTER:            return adapter.pointer_ != nullptr;
    case StatusTopic::CLIPBOARD:          return adapter.clipboard_ != nullptr;
    case StatusTopic::USB:                return adapter.usb_ != nullptr;
    case StatusTopic::AUDIO_DEVICES:      return adapter.audio_devices_ != nullptr;
    case StatusTopic::CAMERAS:            return adapter.cameras_ != nullptr;
    case StatusTopic::NETWORK_INTERFACES: return adapter.network_interfaces_ != nullptr;
    case StatusTopic::INPUT_DEVICES:      return adapter.input_devices_ != nullptr;
    case StatusTopic::INPUT_METHOD:       return adapter.input_method_ != nullptr;
    }
    return false;
}

/**
 * @brief Applies a lightweight support probe before a status query or subscription starts.
 * @param topic System state to inspect.
 * @return False for a missing implementation or absent system capability.
 */
bool Internal::SupportsStatusTopic(StatusTopic topic) {
    if (!HasStatusReader(topic)) {
        return false;
    }
    if (const auto supported = NativeStatusAdapter().supports_status_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            return supported(topic);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            // A failed probe leaves the actual reader responsible for reporting access errors.
        }
#endif
    }
    return true;
}

/**
 * @brief Returns expected native coverage and keeps sampling available on discovery failure.
 * @param topic System state to observe.
 * @return Expected coverage in the current session.
 */
ObservationSource Internal::ExpectedStatusSource(StatusTopic topic) noexcept {
    if (const auto source = NativeStatusAdapter().status_source_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            return source(topic);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            // Failure to inspect a native session must not prevent snapshot observation.
        }
#endif
    }
    return ObservationSource::SAMPLED;
}

/**
 * @brief Queries status access and the anticipated source of subscription updates.
 * @param topic System state to inspect.
 * @param operation Reading or subscribing.
 * @return Current availability and, for a supported subscription, the anticipated source.
 * @see StatusEvent::source_
 */
StatusCapability Backend::Query(StatusTopic topic, StatusOperation operation) const {
    if ((operation != StatusOperation::READ && operation != StatusOperation::SUBSCRIBE) ||
        (operation == StatusOperation::SUBSCRIBE && !kHasStatusWorker) ||
        !SupportsStatusTopic(topic)) {
        return {Availability::UNSUPPORTED, std::nullopt};
    }
    const auto availability = [&] {
        /*
         * The wall clock is always readable. Time-zone metadata is optional and only
         * needed when returning an actual snapshot.
         */
        if (topic == StatusTopic::CLOCK) {
            return Availability::AVAILABLE;
        }
        if (topic == StatusTopic::CLIPBOARD && NativeStatusAdapter().clipboard_availability_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            try {
#endif
                return NativeStatusAdapter().clipboard_availability_();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            } catch (...) {
                return Availability::UNAVAILABLE;
            }
#endif
        }
        const auto  status = GetStatus(topic);
        const auto* error  = std::get_if<Error>(&status);
        return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
    }();
    if (operation == StatusOperation::SUBSCRIBE && availability != Availability::UNSUPPORTED) {
        return {availability, ExpectedStatusSource(topic)};
    }
    return {availability, std::nullopt};
}

/**
 * @brief Checks permission and availability of a status control.
 * @param control Control to check.
 * @return Current control availability.
 */
Availability Backend::Query(SystemControl control) const {
    const auto& adapter = NativeStatusAdapter();
    if (control == SystemControl::CLIPBOARD_TEXT && !adapter.write_clipboard_) {
        return Availability::UNSUPPORTED;
    }
    if (const auto provider = adapter.control_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            const auto availability = provider(control);
            if (availability != Availability::UNSUPPORTED ||
                control != SystemControl::CLIPBOARD_TEXT) {
                return availability;
            }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            return Availability::UNAVAILABLE;
        }
#endif
    }
    if (control == SystemControl::CLIPBOARD_TEXT) {
        return Query(StatusTopic::CLIPBOARD, StatusOperation::READ).availability_;
    }
    return Availability::UNSUPPORTED;
}

/**
 * @brief Reads clipboard text only in response to the current API call.
 * @return UTF-8 clipboard text, an empty optional, or a platform error.
 */
Result<std::optional<std::string>> Backend::GetClipboardText() const {
    auto result = InvokeNative(NativeStatusAdapter().read_clipboard_);
    if (const auto* text = std::get_if<std::optional<std::string>>(&result);
        text && *text && ((*text)->size() > kClipboardTextLimit || !ValidNativeText(**text))) {
        return Unavailable("Clipboard text is too large or is not valid UTF-8");
    }
    return result;
}

/**
 * @brief Validates plain text before publishing it to the selected clipboard provider.
 * @param text Clipboard contents as UTF-8.
 * @return Publication result from the platform.
 */
ActionResult Backend::SetClipboardText(std::string_view text) const {
    if (text.size() > kClipboardTextLimit || !ValidNativeText(text)) {
        return Error{
            ErrorCode::INVALID_ARGUMENT, "Clipboard text must be valid UTF-8 within 64 KiB"};
    }
    return InvokeNative(NativeStatusAdapter().write_clipboard_, text);
}

/**
 * @brief Returns the current USB inventory in the provider's stable device order.
 * @return Visible devices or an error obtaining them.
 */
Result<UsbStatus> Backend::GetUsbDevices() const {
    return ReadUsbStatus();
}

/**
 * @brief Reads the current headphone and microphone endpoint inventory.
 * @return Ordered endpoint inventory or a platform error.
 */
Result<AudioDevicesStatus> Backend::GetAudioDevices() const {
    auto result = ReadStatusTopic(StatusTopic::AUDIO_DEVICES);
    if (auto* value = std::get_if<StatusValue>(&result)) {
        return std::get<AudioDevicesStatus>(std::move(*value));
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Checks reported connection state independently of the default audio route.
 * @param kind Type of endpoint to check.
 * @return Connection state, unknown when the provider cannot decide, or an error.
 */
Result<std::optional<bool>> Backend::HasConnectedAudioDevice(AudioDeviceKind kind) const {
    if (kind != AudioDeviceKind::HEADPHONES && kind != AudioDeviceKind::MICROPHONE &&
        kind != AudioDeviceKind::SPEAKER) {
        return Error{ErrorCode::INVALID_ARGUMENT, "Unknown audio device kind"};
    }
    /*
     * Endpoint presence is independent of the inventory's presentation order.
     */
    auto result = InvokeNative(NativeStatusAdapter().audio_devices_);
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    const auto& snapshot = std::get<AudioDevicesStatus>(result);
    bool        unknown  = snapshot.application_scope_;
    for (const auto& device : snapshot.devices_) {
        if (device.kind_ == kind) {
            if (device.connected_.value_or(false)) {
                return std::optional<bool>(true);
            }
            unknown |= !device.connected_.has_value();
        }
    }
    return unknown ? std::nullopt : std::optional<bool>(false);
}

/**
 * @brief Reads and normalizes visible camera identities.
 * @return Camera inventory or a platform error.
 */
Result<CameraStatus> Backend::GetCameras() const {
    auto result = ReadStatusTopic(StatusTopic::CAMERAS);
    if (auto* value = std::get_if<StatusValue>(&result)) {
        return std::get<CameraStatus>(std::move(*value));
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Checks microphone presence independently of the application's current route.
 * @return Presence, an undetermined state, or a provider error.
 */
Result<std::optional<bool>> Backend::HasMicrophone() const {
    return HasConnectedAudioDevice(AudioDeviceKind::MICROPHONE);
}

/**
 * @brief Checks speaker presence through the platform's audio inventory.
 * @return Presence, an undetermined state, or a provider error.
 */
Result<std::optional<bool>> Backend::HasSpeaker() const {
    return HasConnectedAudioDevice(AudioDeviceKind::SPEAKER);
}

/**
 * @brief Counts the camera identities visible to the current provider.
 * @return Device count or a platform error.
 */
Result<std::size_t> Backend::GetCameraCount() const {
    auto result = GetCameras();
    if (const auto* snapshot = std::get_if<CameraStatus>(&result)) {
        return snapshot->device_ids_.size();
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Checks presence using the same inventory as the count and subscription.
 * @return True when at least one camera is visible, or a platform error.
 */
Result<bool> Backend::HasCamera() const {
    /*
     * Repeated IDs still identify a present camera. Counting distinct devices is only
     * necessary for GetCameraCount().
     */
    auto result = InvokeNative(NativeStatusAdapter().cameras_);
    if (const auto* snapshot = std::get_if<CameraStatus>(&result)) {
        return !snapshot->device_ids_.empty();
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Reads the sorted input device inventory.
 * @return Attached devices and covered roles or a platform error.
 */
Result<InputDevicesStatus> Backend::GetInputDevices() const {
    auto result = ReadStatusTopic(StatusTopic::INPUT_DEVICES);
    if (auto* value = std::get_if<StatusValue>(&result)) {
        return std::get<InputDevicesStatus>(std::move(*value));
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Distinguishes missing devices from roles the provider cannot enumerate.
 * @param kind Role to check.
 * @return Device presence or a platform error.
 */
Result<bool> Backend::HasInputDevice(InputDeviceKind kind) const {
    switch (kind) {
    case InputDeviceKind::KEYBOARD:
    case InputDeviceKind::MOUSE:
    case InputDeviceKind::TOUCHPAD:
    case InputDeviceKind::GAMEPAD:  break;
    default:                        return Error{ErrorCode::INVALID_ARGUMENT, "Unknown input device kind"};
    }
    /*
     * A presence query can stop at the first matching role in native enumeration order.
     */
    auto result = InvokeNative(NativeStatusAdapter().input_devices_);
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    const auto& snapshot  = std::get<InputDevicesStatus>(result);
    const auto& supported = snapshot.supported_kinds_;
    if (std::find(supported.begin(), supported.end(), kind) == supported.end()) {
        return Unsupported();
    }
    const auto& devices = snapshot.devices_;
    return std::any_of(devices.begin(), devices.end(), [kind](const auto& device) {
        return device.kind_ == kind;
    });
}

/**
 * @brief Reads the current platform input method without observing keyboard events.
 * @return The selected input source or the provider's access or support error.
 */
Result<InputMethodStatus> Backend::GetInputMethod() const {
    return InvokeNative(NativeStatusAdapter().input_method_);
}

/**
 * @brief Reads the visible system trash state.
 * @return The trash scope and contents status, or a platform error.
 */
Result<TrashStatus> Backend::GetTrashStatus() const {
    return InvokeNative(NativeStatusAdapter().trash_);
}

/**
 * @brief Reads battery, charging and external power state.
 * @return The current power snapshot or a platform error.
 */
Result<PowerStatus> Backend::GetPowerStatus() const {
    return InvokeNative(NativeStatusAdapter().power_);
}

/**
 * @brief Reads system time and any reported local time-zone information.
 * @return The current wall time and optional time zone and UTC offset.
 */
ClockStatus Backend::GetClockStatus() const {
    return ReadClock();
}

/**
 * @brief Reads the local Bluetooth radio state.
 * @return The adapter snapshot or a permission or platform error.
 */
Result<BluetoothStatus> Backend::GetBluetoothStatus() const {
    return InvokeNative(NativeStatusAdapter().bluetooth_);
}

/**
 * @brief Checks adapter presence without treating loss of access as absence.
 * @return Hardware presence, or the reason it could not be determined.
 */
Result<bool> Backend::HasBluetooth() const {
    if (const auto reader = NativeStatusAdapter().has_bluetooth_) {
        return InvokeNative(reader);
    }
    auto status = GetBluetoothStatus();
    if (auto* error = std::get_if<Error>(&status)) {
        return std::move(*error);
    }
    const auto& bluetooth = std::get<BluetoothStatus>(status);
    switch (bluetooth.state_) {
    case BluetoothState::NOT_PRESENT: return false;
    case BluetoothState::UNKNOWN:
    case BluetoothState::UNAVAILABLE:
        if (!bluetooth.adapter_) {
            return Unavailable("Bluetooth adapter presence is unknown");
        }
        return true;
    default: return true;
    }
}

/**
 * @brief Reports the stable Bluetooth switch value from the current snapshot.
 * @return True for on, false for off, or the reason the switch value is indeterminate.
 */
Result<bool> Backend::IsBluetoothEnabled() const {
    auto status = GetBluetoothStatus();
    if (auto* error = std::get_if<Error>(&status)) {
        return std::move(*error);
    }
    switch (std::get<BluetoothStatus>(status).state_) {
    case BluetoothState::ON:              return true;
    case BluetoothState::OFF:
    case BluetoothState::LOW_ENERGY_ONLY: return false;
    case BluetoothState::NOT_PRESENT:     return Unavailable("No Bluetooth adapter");
    default:                              return Unavailable("The Bluetooth switch has no stable state");
    }
}

/**
 * @brief Reads output volume, mute and device state.
 * @return Values reported by the current audio provider or a platform error.
 */
Result<AudioStatus> Backend::GetAudioStatus() const {
    return InvokeNative(NativeStatusAdapter().audio_);
}

/**
 * @brief Returns the volume of the current default output independently of mute.
 * @return Reported volume percentage or a platform error.
 */
Result<std::optional<int>> Backend::GetOutputVolume() const {
    auto status = GetAudioStatus();
    if (const auto* audio = std::get_if<AudioStatus>(&status)) {
        return audio->volume_percent_;
    }
    return std::get<Error>(std::move(status));
}

/**
 * @brief Reads the local Wi-Fi link state.
 * @return The reported network interface status or a platform error.
 */
Result<WifiStatus> Backend::GetWifiStatus() const {
    return InvokeNative(NativeStatusAdapter().wifi_);
}

/**
 * @brief Reads a normalized local network interface inventory.
 * @return Interfaces and addresses visible to this process or a platform error.
 */
Result<NetworkInterfacesStatus> Backend::GetNetworkInterfaces() const {
    auto result = ReadStatusTopic(StatusTopic::NETWORK_INTERFACES);
    if (auto* value = std::get_if<StatusValue>(&result)) {
        return std::get<NetworkInterfacesStatus>(std::move(*value));
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Reads display brightness and the associated display state.
 * @return The display snapshot or a platform error.
 */
Result<DisplayStatus> Backend::GetDisplayStatus() const {
    return InvokeNative(NativeStatusAdapter().display_);
}

/**
 * @brief Reads the pointer location in the current desktop session.
 * @return Global coordinates or a platform error when the session cannot expose them.
 */
Result<PointerPosition> Backend::GetPointerPosition() const {
    return InvokeNative(NativeStatusAdapter().pointer_);
}

/**
 * @brief Requests operating system permission for native pointer movement notifications.
 * @return Success when access is granted or a permission or support error.
 * @details Request from the app's main thread in response to a user action.
 */
ActionResult Backend::RequestPointerAccess() const {
    return InvokeNative(NativeStatusAdapter().request_pointer_access_);
}

/**
 * @brief Reads the current value or access state for a status topic.
 * @param topic System state to read.
 * @return A typed snapshot or an error describing the current access failure.
 */
Result<StatusValue> Backend::GetStatus(StatusTopic topic) const {
    return ReadStatusTopic(topic);
}

/**
 * @brief Requests a change to the Bluetooth radio power state.
 * @param enabled Whether to enable the radio.
 * @return Success if the request was accepted, or a platform error.
 */
ActionResult Backend::SetBluetoothEnabled(bool enabled) const {
    return InvokeNative(NativeStatusAdapter().set_bluetooth_, enabled);
}

/**
 * @brief Requests Bluetooth access using the system authorization flow.
 * @return Success if the flow was started, or a platform error.
 */
ActionResult Backend::RequestBluetoothAccess() const {
    return InvokeNative(NativeStatusAdapter().request_bluetooth_access_);
}

/**
 * @brief Sets the output audio level.
 * @param percent Output level in the inclusive range 0 through 100.
 * @return Success if the provider accepted the level, or an error.
 */
ActionResult Backend::SetOutputVolume(int percent) const {
    if (!ValidPercent(percent)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "Output volume must be between 0 and 100"};
    }
    return InvokeNative(NativeStatusAdapter().set_volume_, percent);
}

/**
 * @brief Sets the output mute state.
 * @param muted Whether to mute the output.
 * @return Success if the provider accepted the state, or an error.
 */
ActionResult Backend::SetOutputMuted(bool muted) const {
    return InvokeNative(NativeStatusAdapter().set_mute_, muted);
}

/**
 * @brief Sets brightness on the supported display.
 * @param percent Display brightness in the inclusive range 0 through 100.
 * @return Success if the display accepted the level, or an error.
 */
ActionResult Backend::SetBrightness(int percent) const {
    if (!ValidPercent(percent)) {
        return Error{ErrorCode::INVALID_ARGUMENT, "Brightness must be between 0 and 100"};
    }
    return InvokeNative(NativeStatusAdapter().set_brightness_, percent);
}

}  // namespace XOS::Platform
