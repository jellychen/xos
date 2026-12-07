/**
 * @file audio-track-info.h
 * @brief Describes a single audio track discovered in a media container.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_TRACK_INFO_H
#define NXR_COMPONENTS_AUDIO_AUDIO_TRACK_INFO_H

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace XOS {

/**
 * @brief Describes the source format of an audio track before conversion to mixer PCM.
 */
struct AudioTrackInfo {
    /**
     * @brief Stream index used to explicitly select this track.
     */
    int index_{};

    /**
     * @brief Short codec name, such as opus, flac, or mp3.
     */
    std::string codec_;

    /**
     * @brief Original sample rate in hertz and number of channels, or zero when unknown.
     */
    int sample_rate_{};
    int channels_{};

    /**
     * @brief Source sample precision in bits, when provided for the track.
     */
    std::optional<int> sample_bit_depth_;

    /**
     * @brief Original channel layout when declared by the container.
     */
    std::string channel_layout_;

    /**
     * @brief Duration in seconds and estimated bit rate in bits per second, when available.
     */
    std::optional<double>       duration_;
    std::optional<std::int64_t> bit_rate_;

    /**
     * @brief Track tags such as language or title.
     */
    std::map<std::string, std::string> tags_;

    /**
     * @brief Container codec configuration and availability of a registered decoder.
     */
    std::vector<std::byte> codec_config_;
    bool                   can_decode_{};
};

}  // namespace XOS

#endif
