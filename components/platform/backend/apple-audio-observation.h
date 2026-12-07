/**
 * @file apple-audio-observation.h
 * @brief Reads and observes portable AVAudioSession status.
 */

#ifndef NXR_PLATFORM_BACKEND_APPLE_AUDIO_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_APPLE_AUDIO_OBSERVATION_H

#include "native-observation.h"
#include "result.h"
#include "status/audio-status.h"

namespace XOS::Platform::Internal {

/**
 * @brief Reads the AVAudioSession output level and route name when available.
 * @return Current session output information.
 */
Result<AudioStatus> ReadAppleAudioStatus();

/**
 * @brief Observes AVAudioSession output volume and route changes.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveAppleAudio(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_APPLE_AUDIO_OBSERVATION_H
