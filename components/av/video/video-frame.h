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

/**
 * @brief Packed RGBA8 image in display orientation with presentation timing.
 */
struct VideoFrame {
    MediaTime                 timestamp_{};  ///< Presentation time on the container timeline.
    MediaTime                 duration_{};   ///< Source frame duration, or zero if unknown.
    int                       width_{};      ///< Image width in pixels.
    int                       height_{};     ///< Image height in pixels.
    int                       stride_{};     ///< Bytes between adjacent row starts.
    std::vector<std::uint8_t> pixels_;       ///< RGBA rows followed by optional padding bytes.
    bool                      opaque_{};     ///< True when every pixel has full alpha.
};

/**
 * @brief Shared image that can outlive the reader or player.
 */
using VideoFramePtr = std::shared_ptr<const VideoFrame>;

}  // namespace XOS::AV

#endif
