/**
 * @file status-internal.h
 * @brief Defines the private adapter between portable status APIs and platform operations.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_INTERNAL_H
#define NXR_PLATFORM_BACKEND_STATUS_INTERNAL_H

#include "backend-internal.h"
#include "native-observation.h"
#include "network-interface-native.h"
#include "peripheral-native.h"

#if !defined(__wasi__) && (!defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__))
#define NXR_PLATFORM_HAS_STATUS_WORKER
#endif

namespace XOS::Platform::Internal {

/**
 * @brief Reports whether this build can start an asynchronous status worker.
 */
inline constexpr bool kHasStatusWorker =
#if defined(NXR_PLATFORM_HAS_STATUS_WORKER)
    true;
#else
    false;
#endif

/**
 * @brief Describes the operations supplied by the selected platform translation unit.
 */
struct StatusAdapter {
    Result<TrashStatus> (*trash_)()         = nullptr;
    Result<PowerStatus> (*power_)()         = nullptr;
    void (*clock_)(ClockStatus&)            = nullptr;
    Result<BluetoothStatus> (*bluetooth_)() = nullptr;
    Result<AudioStatus> (*audio_)()         = nullptr;
    Result<WifiStatus> (*wifi_)()           = nullptr;
    Result<DisplayStatus> (*display_)()     = nullptr;

    Availability (*control_)(SystemControl)     = nullptr;
    ActionResult (*set_bluetooth_)(bool)        = nullptr;
    ActionResult (*request_bluetooth_access_)() = nullptr;
    ActionResult (*set_volume_)(int)            = nullptr;
    ActionResult (*set_mute_)(bool)             = nullptr;
    ActionResult (*set_brightness_)(int)        = nullptr;
    Result<CalendarStatus> (*calendar_)()       = nullptr;
    /**
     * @brief Reader for global desktop coordinates, when provided by the target.
     */
    Result<PointerPosition> (*pointer_)() = nullptr;
    /**
     * @brief Starts the operating system permission flow for global pointer notifications.
     */
    ActionResult (*request_pointer_access_)()                = nullptr;
    ObservationSource (*status_source_)(StatusTopic)         = nullptr;
    NativeObservation (*observe_)(StatusTopic, SignalStatus) = nullptr;

    /**
     * @brief Reads clipboard revision metadata without returning text to subscribers.
     */
    Result<ClipboardStatus> (*clipboard_)() = nullptr;
    /**
     * @brief Reads plain text on an explicit application request.
     */
    Result<std::optional<std::string>> (*read_clipboard_)() = nullptr;
    /**
     * @brief Writes validated UTF-8 clipboard text.
     */
    ActionResult (*write_clipboard_)(std::string_view) = nullptr;
    /**
     * @brief Reads the visible USB inventory.
     */
    Result<UsbStatus> (*usb_)() = nullptr;
    /**
     * @brief Reads headphone and microphone endpoints and their reported connection state.
     */
    Result<AudioDevicesStatus> (*audio_devices_)() = nullptr;
    /**
     * @brief Probes clipboard metadata availability without performing a content sample.
     */
    Availability (*clipboard_availability_)() = nullptr;
    /**
     * @brief Detects features missing from the OS, SDK, or hardware without reading a snapshot.
     */
    bool (*supports_status_)(StatusTopic) = nullptr;
    /** @brief Reads camera identities exposed by the native capture provider. */
    Result<CameraStatus> (*cameras_)() = nullptr;
    /** @brief Reads attached input devices without opening an event stream. */
    Result<InputDevicesStatus> (*input_devices_)() = nullptr;
    /**
     * @brief Reads locally visible network interfaces and their address records.
     */
    Result<NetworkInterfacesStatus> (*network_interfaces_)() = nullptr;
    /**
     * @brief Reads the selected keyboard input source exposed to the current session.
     */
    Result<InputMethodStatus> (*input_method_)() = nullptr;
    /**
     * @brief Reads adapter presence separately when the platform exposes a hardware inventory.
     */
    Result<bool> (*has_bluetooth_)() = nullptr;
};

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const StatusAdapter& NativeStatusAdapter();

/**
 * @brief Reads a status snapshot using the selected platform adapter.
 * @param topic System state to read.
 * @return Requested snapshot or an error if the platform cannot provide it.
 */
Result<StatusValue> ReadStatusTopic(StatusTopic topic);

/**
 * @brief Checks whether the adapter implements a reader for a topic.
 * @param topic System state to check.
 * @return True when a reader is installed.
 */
bool HasStatusReader(StatusTopic topic);

/**
 * @brief Checks static and runtime support for reading or subscribing to a topic.
 * @param topic System state to inspect.
 * @return False for a capability known to be unsupported by this target.
 */
bool SupportsStatusTopic(StatusTopic topic);

/**
 * @brief Checks anticipated native coverage without requiring an active registration.
 * @param topic System state to observe.
 * @return Expected observation source or sampled coverage when discovery fails.
 */
ObservationSource ExpectedStatusSource(StatusTopic topic) noexcept;

/**
 * @brief Checks the range of a status percentage.
 * @param percent Value supplied by the operating system.
 * @return The value in the inclusive range 0 through 100, or an empty value.
 */
inline std::optional<int> ValidPercent(int percent) {
    if (percent < 0 || percent > 100) {
        return std::nullopt;
    }
    return percent;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_STATUS_INTERNAL_H
