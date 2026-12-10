/**
 * @file audio-clip.h
 * @brief Defines an independently placed audio clip.
 */

#ifndef XOS_AV_VIDEO_AUDIO_CLIP_H
#define XOS_AV_VIDEO_AUDIO_CLIP_H

#include "video-info.h"

#include <filesystem>

namespace XOS::AV {

/**
 * @brief One layer of audio placed on the output timeline.
 */
struct AudioClip {
    std::filesystem::path    path_;      ///< Local audio or video file with an audio stream.
    MediaTime                at_{};      ///< Start on the output timeline.
    MediaTime                start_{};   ///< Offset relative to the source audio track.
    std::optional<MediaTime> duration_;  ///< Length, or the remainder of the track.
    float                    gain_{1};   ///< Linear gain in [0, 4].
};

}  // namespace XOS::AV

#endif
