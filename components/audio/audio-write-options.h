/**
 * @file audio-write-options.h
 * @brief Declares output settings for encoding and muxing an audio file.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_WRITE_OPTIONS_H
#define NXR_COMPONENTS_AUDIO_AUDIO_WRITE_OPTIONS_H

#include "audio-format.h"

#include <cstdint>
#include <map>
#include <string>

namespace XOS {

/**
 * @brief Selects output format, encoding, channel count, sample rate, and tags.
 */
struct AudioWriteOptions {
    /**
     * @brief Output muxer name, or empty to infer it from the destination extension.
     */
    std::string format_;

    /**
     * @brief FFmpeg encoder name, or empty to use the container's default audio encoder.
     */
    std::string encoder_;

    /**
     * @brief Output sample rate in hertz and channel count supported by the chosen encoder.
     */
    int sample_rate_{kAudioSampleRate};
    int channel_count_{static_cast<int>(kAudioChannelCount)};

    /**
     * @brief Target bit rate in bits per second, or zero for the encoder default.
     */
    std::int64_t bit_rate_{};

    /**
     * @brief Container metadata to write, when supported by its muxer.
     */
    std::map<std::string, std::string> tags_;

    /**
     * @brief Optional output channel layout name, for example "5.1(side)".
     * @details Empty selects the default layout for channel_count_.
     */
    std::string channel_layout_;
};

}  // namespace XOS

#endif
