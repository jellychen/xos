/**
 * @file observation.h
 * @brief Native macOS status observation registrations.
 */

#ifndef NXR_PLATFORM_BACKEND_MACOS_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_MACOS_OBSERVATION_H

#include "../../native-observation.h"

#import <CoreAudio/CoreAudio.h>

namespace XOS::Platform::Internal {

/**
 * @brief Observes changes to the user’s trash directory.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacTrash(SignalStatus signal);
/**
 * @brief Observes changes to power sources and low-power mode.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacPower(SignalStatus signal);
/**
 * @brief Observes the default CoreAudio output and its volume and mute.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacAudio(SignalStatus signal);
/**
 * @brief Observes CoreWLAN link, signal, and power state changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacWifi(SignalStatus signal);
/**
 * @brief Observes display topology changes reported by CoreGraphics.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveMacDisplay(SignalStatus signal);

/**
 * @brief Looks up the current default Core Audio output device.
 * @return The output device ID or the unknown-device sentinel if no device was found.
 */
AudioDeviceID MacDefaultAudioOutput();

/**
 * @brief Selects the virtual main volume address for the output device, with a scalar volume
 * fallback.
 * @param device Core Audio output device to inspect.
 * @return The property address to query or observe.
 */
AudioObjectPropertyAddress MacVolumeAddress(AudioDeviceID device);

/**
 * @brief Provides the output-scope mute property address shared by reads and listeners.
 * @return The Core Audio address for the master mute state.
 */
AudioObjectPropertyAddress MacMuteAddress();

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_MACOS_OBSERVATION_H
