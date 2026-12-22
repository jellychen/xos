/**
 * @file video-clip.h
 * @brief Defines one file-backed segment of the video timeline.
 */

#ifndef XOS_AV_VIDEO_CLIP_H
#define XOS_AV_VIDEO_CLIP_H

#include "clip-fade.h"
#include "video-placement.h"

#include <filesystem>

namespace XOS::AV {

/**
 * @brief One source range on the video timeline.
 */
struct VideoClip {
    std::filesystem::path    path_;        ///< Local video file.
    MediaTime                start_{};     ///< First time to use relative to the source container.
    std::optional<MediaTime> duration_;    ///< Length, or the remainder of the source.
    bool include_audio_{true};             ///< Mix the source audio when it overlaps the segment.
    std::optional<MediaTime> at_;          ///< Output start, or append at the video timeline end.
    int                      layer_{};     ///< Higher layers draw above lower layers.
    VideoPlacement           placement_;   ///< Fit the source inside this canvas rectangle.
    float                    opacity_{1};  ///< Picture layer opacity in [0, 1].
    ClipFade                 fade_{};      ///< Picture fades relative to the trimmed video.
    float                    audio_gain_{1};  ///< Embedded audio gain in [0, 4].
    ClipFade                 audio_fade_{};   ///< Fades over the embedded audio overlap.
};

}  // namespace XOS::AV

#endif
