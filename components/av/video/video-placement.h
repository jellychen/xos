/**
 * @file video-placement.h
 * @brief Defines the visible rectangle of a video layer.
 */

#ifndef XOS_AV_VIDEO_PLACEMENT_H
#define XOS_AV_VIDEO_PLACEMENT_H

namespace XOS::AV {

/**
 * @brief Normalized canvas rectangle. The video is fitted inside it without stretching.
 */
struct VideoPlacement {
    double x_{};        ///< Left edge as a fraction of canvas width.
    double y_{};        ///< Top edge as a fraction of canvas height.
    double width_{1};   ///< Fraction of canvas width occupied by the rectangle.
    double height_{1};  ///< Fraction of canvas height occupied by the rectangle.
};

}  // namespace XOS::AV

#endif
