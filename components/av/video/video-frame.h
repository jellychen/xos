/**
 * @file video-frame.h
 * @brief Defines an owned decoded image used for rendering and editing.
 */

#ifndef XOS_AV_VIDEO_FRAME_H
#define XOS_AV_VIDEO_FRAME_H

#include "video-info.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace XOS::AV {

class VideoSurface;

/**
 * @brief Image in display orientation with presentation timing.
 * @details RGBA8 by default. Presentation output may supply a surface instead of packed pixels.
 */
struct VideoFrame {
    MediaTime                 timestamp_{};  ///< Presentation time on the container timeline.
    MediaTime                 duration_{};   ///< Source frame duration, or zero if unknown.
    int                       width_{};      ///< Image width in pixels.
    int                       height_{};     ///< Image height in pixels.
    int                       stride_{};     ///< Bytes between adjacent row starts.
    std::vector<std::uint8_t> pixels_;       ///< RGBA rows followed by optional padding bytes.
    bool                      opaque_{};     ///< True when every pixel has full alpha.
    std::shared_ptr<const VideoSurface>
        surface_;  ///< Optional retained image instead of RGBA rows.
};

/**
 * @brief Shared image that can outlive the reader or player.
 */
using VideoFramePtr = std::shared_ptr<const VideoFrame>;

}  // namespace XOS::AV

#endif
