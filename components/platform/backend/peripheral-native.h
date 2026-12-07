/**
 * @file peripheral-native.h
 * @brief Declares clipboard and USB adapters used by platforms with those capabilities.
 */

#ifndef NXR_PLATFORM_BACKEND_PERIPHERAL_NATIVE_H
#define NXR_PLATFORM_BACKEND_PERIPHERAL_NATIVE_H

#include "native-observation.h"
#include "result.h"
#include "status/clipboard-status.h"
#include "status/usb-status.h"
#include "status/audio-devices-status.h"
#include "status/camera-status.h"
#include "status/input-devices-status.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace XOS::Platform::Internal {

/**
 * @brief Maximum size of plain text exchanged with the system clipboard.
 */
inline constexpr std::size_t kClipboardTextLimit = 64 * 1024;

/**
 * @brief Reads clipboard change metadata from the current session.
 * @return The current revision or a clipboard access error.
 */
Result<ClipboardStatus> ReadNativeClipboardStatus();

/**
 * @brief Reads plain text from the selected platform clipboard.
 * @return UTF-8 text, no plain-text item, or an access error.
 */
Result<std::optional<std::string>> ReadNativeClipboardText();

/**
 * @brief Publishes plain text to the selected platform clipboard.
 * @param text Validated UTF-8 contents.
 * @return Success or the platform publication error.
 */
ActionResult WriteNativeClipboardText(std::string_view text);

/**
 * @brief Reads the current USB device inventory from the platform.
 * @return Visible devices or an error obtaining them.
 */
Result<UsbStatus> ReadNativeUsbStatus();

/**
 * @brief Registers native USB topology notifications on platforms with a dedicated observer.
 * @param signal Callback that requests the next USB inventory.
 * @return Native registration when available.
 */
NativeObservation ObserveNativeUsb(SignalStatus signal);

/**
 * @brief Registers native clipboard notifications on platforms with a dedicated observer.
 * @param signal Callback that wakes the observation worker.
 * @return Native registration when available.
 */
NativeObservation ObserveNativeClipboard(SignalStatus signal);

/**
 * @brief Reads the native headphone and microphone inventory.
 * @return Visible endpoints or an error obtaining them.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices();

/**
 * @brief Registers native audio endpoint or route notifications.
 * @param signal Callback that wakes the observation worker.
 * @return Native registration when available.
 */
NativeObservation ObserveNativeAudioDevices(SignalStatus signal);

/**
 * @brief Enumerates cameras without starting a capture session.
 * @return Visible camera identities or an error from the native provider.
 */
Result<CameraStatus> ReadNativeCameras();

/**
 * @brief Applies the Apple runtime's version restriction to the camera topic.
 * @param topic Proposed status topic.
 * @return Whether the runtime supports the topic.
 */
bool SupportsAppleCameraStatus(StatusTopic topic);

/**
 * @brief Attaches to Apple camera attachment notifications.
 * @param signal Callback used to refresh the current inventory.
 * @return Owning notification token.
 */
NativeObservation ObserveAppleCameras(SignalStatus signal);

/**
 * @brief Enumerates attached input devices and their native roles.
 * @return Visible devices and supported roles or a provider error.
 */
Result<InputDevicesStatus> ReadNativeInputDevices();

/**
 * @brief Listens for Apple keyboard, mouse and game controller attachment.
 * @param signal Worker notification callback.
 * @return Owning notification token.
 */
NativeObservation ObserveAppleInputDevices(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_PERIPHERAL_NATIVE_H
