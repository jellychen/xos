/**
 * @file clip-fade.h
 * @brief Defines linear fades for one picture or audio layer.
 */

#ifndef XOS_AV_VIDEO_CLIP_FADE_H
#define XOS_AV_VIDEO_CLIP_FADE_H

#include "video-info.h"

namespace XOS::AV {

/**
 * @brief Nonnegative fade lengths whose sum must fit the trimmed layer.
 * @details The multiplier is sampled at each frame start. Zero disables that edge.
 */
struct ClipFade {
    MediaTime in_{};   ///< Rise from zero at the start to full opacity or gain.
    MediaTime out_{};  ///< Fall from full opacity or gain to zero at the exclusive end.
};

}  // namespace XOS::AV

#endif
