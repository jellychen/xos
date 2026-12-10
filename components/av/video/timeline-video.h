/**
 * @file timeline-video.h
 * @brief Describes one prepared video layer.
 */

#ifndef XOS_AV_VIDEO_TIMELINE_VIDEO_H
#define XOS_AV_VIDEO_TIMELINE_VIDEO_H

#include "video-clip.h"

namespace XOS::AV::Detail {

/**
 * @brief A validated picture range with its resolved placement on the output timeline.
 */
struct TimelineVideo {
    VideoClip clip_;   ///< Source path, source trim and picture placement.
    MediaTime begin_;  ///< Inclusive output start.
    MediaTime end_;    ///< Exclusive output end.
    int       track_;  ///< Selected input stream index.
};

}  // namespace XOS::AV::Detail

#endif
