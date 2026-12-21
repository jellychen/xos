/**
 * @file clip-scale.h
 * @brief Maps the default [-1, 1] clip rectangle into a view's viewport within the target.
 */

#ifndef NXR_RENDER_SCENE_CLIP_SCALE_H
#define NXR_RENDER_SCENE_CLIP_SCALE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Maps the default [-1, 1] clip rectangle into a view's viewport within the target.
 */
struct ClipScale {
    /**
     * @brief Horizontal viewport fraction.
     */
    float scale_x_;

    /**
     * @brief Vertical viewport fraction.
     */
    float scale_y_;

    /**
     * @brief Horizontal clip-space offset.
     */
    float offset_x_;

    /**
     * @brief Vertical clip-space offset.
     */
    float offset_y_;
};

}  // namespace XOS::Nerion::Detail
#endif
