/**
 * @file observation.h
 * @brief HarmonyOS native event and audio interface declarations.
 */

#ifndef NXR_PLATFORM_BACKEND_HARMONYOS_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_HARMONYOS_OBSERVATION_H

#include "../../native-observation.h"
#include "../../result.h"
#include "../../status/audio-status.h"

#include <dlfcn.h>

namespace XOS::Platform::Internal {

/**
 * @brief Resolves an optional NDK entry point without requiring it at load time.
 * @param library Dynamic library handle, possibly null.
 * @param name Name exported by the system library.
 * @return The callable symbol or a null pointer.
 */
template <class T>
T HarmonySymbol(void* library, const char* name) {
    return library ? reinterpret_cast<T>(dlsym(library, name)) : nullptr;
}

/**
 * @brief Reads media stream volume and optional mute state.
 * @return The current snapshot or an error describing the provider failure.
 */
Result<AudioStatus> HarmonyAudio();

/**
 * @brief Checks for the native media volume reader.
 * @return True when the current runtime exposes the reader.
 */
bool HasHarmonyAudioReader();

/**
 * @brief Checks for native audio endpoint inventory support.
 * @return True when the SDK and OS expose endpoint inventory.
 */
bool HasHarmonyAudioDevicesReader();

/** @brief Checks the native camera inventory symbols. */
bool HasHarmonyCameraReader();

/** @brief Checks the native input device inventory symbols. */
bool HasHarmonyInputReader();

/**
 * @brief Observes changes to the app-visible HarmonyOS camera inventory.
 * @param signal Worker notification callback.
 * @return Owning registration or an empty token for sampling fallback.
 */
NativeObservation ObserveHarmonyCameras(SignalStatus signal);

/**
 * @brief Observes HarmonyOS input device additions and removals.
 * @param signal Worker notification callback.
 * @return Owning registration or an empty token for sampling fallback.
 */
NativeObservation ObserveHarmonyInputDevices(SignalStatus signal);

/**
 * @brief Checks for clipboard metadata support in the SDK and runtime.
 * @return True when local clipboard revisions are available.
 */
bool HasHarmonyClipboardReader();

/**
 * @brief Checks for plain-text clipboard write support in the SDK and runtime.
 * @return True when the native pasteboard can accept plain text.
 */
bool HasHarmonyClipboardWriter();

/**
 * @brief Checks for native USB host inventory support.
 * @return True when the USB manager exposes list and release operations.
 */
bool HasHarmonyUsbReader();

/**
 * @brief Checks whether the AudioKit callback entry points can be loaded.
 * @return True when both register and unregister are present.
 */
bool HasHarmonyAudioEvents();
/**
 * @brief Checks whether the CommonEvent subscription symbols can be loaded.
 * @return True when all required symbols are present.
 */
bool HasHarmonyCommonEvents();
/**
 * @brief Observes HarmonyOS media volume changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveHarmonyAudio(SignalStatus signal);
/**
 * @brief Observes system clock, power, and USB common events.
 * @param topic Status topic to observe.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveHarmonyCommonEvents(StatusTopic topic, SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_HARMONYOS_OBSERVATION_H
