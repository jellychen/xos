/**
 * @file audio-voice-id.h
 * @brief Defines the identifier for an individual playback instance.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_VOICE_ID_H
#define NXR_COMPONENTS_AUDIO_AUDIO_VOICE_ID_H

#include <cstdint>

namespace XOS {

/**
 * @brief Identifies a playback instance within the mixer that started it.
 */
using AudioVoiceId = std::uint64_t;

/**
 * @brief Sentinel returned when no playback slot is available.
 */
inline constexpr AudioVoiceId kInvalidAudioVoice = 0;

}  // namespace XOS

#endif
