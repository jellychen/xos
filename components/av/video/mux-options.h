/**
 * @file mux-options.h
 * @brief Defines track selection and placement for lossless audio/video muxing.
 */

#ifndef XOS_AV_VIDEO_MUX_OPTIONS_H
#define XOS_AV_VIDEO_MUX_OPTIONS_H

#include "composition-options.h"
#include "video-info.h"

namespace XOS::AV {

/**
 * @brief Track selectors and timing for placing compressed media in one container.
 */
struct MuxOptions {
    std::optional<int> video_track_;    ///< Absolute stream index, or the primary video.
    std::optional<int> audio_track_;    ///< Absolute stream index, or the primary audio.
    MediaTime          audio_delay_{};  ///< Nonnegative delay after the start of the video track.
    ExportControl      control_;        ///< Cancellation and progress for the packet copy.
};

}  // namespace XOS::AV

#endif
