/**
 * @file audio-block.h
 * @brief Describes the PCM format shared by microphone input and speaker output.
 */

#ifndef XOS_RTC_AUDIO_BLOCK_H
#define XOS_RTC_AUDIO_BLOCK_H

#include <array>
#include <chrono>
#include <cstdint>

namespace XOS::Rtc {

/**
 * @brief Sample rate for mono signed 16-bit PCM, in hertz.
 */
inline constexpr int kAudioSampleRate = 48000;

/**
 * @brief Time between consecutive microphone blocks or speaker pulls.
 */
inline constexpr std::chrono::milliseconds kAudioBlockDuration{10};

/**
 * @brief One complete PCM block for SendAudio() or ReadAudio().
 */
using AudioBlock = std::array<std::int16_t, kAudioSampleRate * kAudioBlockDuration.count() / 1000>;

}

#endif
