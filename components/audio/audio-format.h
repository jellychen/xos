/**
 * @file audio-format.h
 * @brief Defines the sample format shared by the audio mixer and output backends.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_FORMAT_H
#define NXR_COMPONENTS_AUDIO_AUDIO_FORMAT_H

#include <cstddef>

namespace XOS {

/**
 * @brief Frames per second for decoded buffers, mixing, and device submissions.
 */
inline constexpr int kAudioSampleRate = 48000;

/**
 * @brief Number of interleaved float samples in each stereo frame, left then right.
 */
inline constexpr std::size_t kAudioChannelCount = 2;

}  // namespace XOS

#endif
