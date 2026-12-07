/**
 * @file observation.h
 * @brief Declares the Windows platform status readers and native event adapters.
 */

#ifndef NXR_PLATFORM_BACKEND_WINDOWS_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_WINDOWS_OBSERVATION_H

#include "../../status-internal.h"

namespace XOS::Platform::Internal {

/**
 * @brief Reads volume and mute from the default Windows multimedia render endpoint.
 * @return An audio snapshot or the native endpoint failure.
 */
Result<AudioStatus> WindowsAudio();

/**
 * @brief Sets the master volume of the default multimedia render endpoint.
 * @param percent Requested volume in the inclusive range from 0 to 100.
 * @return Success if the native endpoint accepted the volume or an error describing the failure.
 */
ActionResult WindowsSetVolume(int percent);

/**
 * @brief Changes the mute state of the default multimedia render endpoint.
 * @param muted Whether to mute the endpoint.
 * @return Success if the native endpoint accepted the state or an error describing the failure.
 */
ActionResult WindowsSetMute(bool muted);

/**
 * @brief Reads the current Wi-Fi adapter and connection snapshot through Native Wi-Fi.
 * @return The portable snapshot or an error accessing the service.
 */
Result<WifiStatus> WindowsWifi();

/**
 * @brief Reads display brightness through DDC or the integrated-panel WMI provider.
 * @return The current brightness snapshot or an error from the available provider.
 */
Result<DisplayStatus> WindowsDisplay();

/**
 * @brief Applies a portable brightness percentage through DDC or WMI.
 * @param percent Requested brightness in the inclusive range from 0 to 100.
 * @return Success after the provider accepts the value, or the native failure.
 */
ActionResult WindowsSetBrightness(int percent);

/**
 * @brief Checks whether the session can read brightness on a DDC-controlled monitor.
 * @return Current availability of the brightness control.
 */
Availability WindowsBrightnessControl();

/**
 * @brief Converts a native Windows status label to UTF-8.
 * @param value Borrowed null-terminated UTF-16 label.
 * @return The converted label, or an empty string when conversion fails.
 */
std::string WindowsStatusUtf8(const wchar_t* value);

/**
 * @brief Observes radio and connection changes reported by Native Wi-Fi.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsWifi(SignalStatus signal);
/**
 * @brief Observes the WASAPI output device, volume and mute.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsAudio(SignalStatus signal);
/**
 * @brief Observes Bluetooth radio state when the WinRT SDK is available.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsRadio(SignalStatus signal);

/**
 * @brief Reads the current brightness of an integrated display through WMI.
 * @return A display snapshot or an error when WMI has no usable result.
 */
Result<DisplayStatus> ReadWindowsWmiBrightness();
/**
 * @brief Observes brightness and display changes reported by Windows.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsBrightness(SignalStatus signal);
/**
 * @brief Registers a hidden message window for native status messages.
 * @param topic Status topic to observe.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveWindowsMessages(StatusTopic topic, SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_WINDOWS_OBSERVATION_H
