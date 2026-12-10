/**
 * @file audio-info.h
 * @brief Describes container metadata and its available audio tracks.
 */

#ifndef NXR_COMPONENTS_AUDIO_AUDIO_INFO_H
#define NXR_COMPONENTS_AUDIO_AUDIO_INFO_H

#include "audio-track-info.h"

#include <vector>

namespace XOS {

/**
 * @brief Container information available after probing a file, memory buffer, or URL.
 */
struct AudioInfo {
    /**
     * @brief Demuxer format names, for example wav or mov,mp4,m4a,3gp,3g2,mj2.
     */
    std::string format_;

    /**
     * @brief Container duration in seconds and bit rate in bits per second, when known.
     */
    std::optional<double>       duration_;
    std::optional<std::int64_t> bit_rate_;

    /**
     * @brief Total encoded size in bytes, when known.
     */
    std::optional<std::int64_t> byte_size_;

    /**
     * @brief Tags declared by the container, for example title and artist.
     */
    std::map<std::string, std::string> tags_;

    /**
     * @brief Audio tracks selectable by their stream indexes.
     */
    std::vector<AudioTrackInfo> tracks_;
};

}  // namespace XOS

#endif
