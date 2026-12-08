/**
 * @file animation-pose.h
 * @brief Holds the resolved properties applied to a component on one frame.
 */

#ifndef NXR_UI_ANIMATION_POSE_H
#define NXR_UI_ANIMATION_POSE_H

#include "include/core/SkMatrix.h"

#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Values resolved for the animated properties of one component.
 */
struct AnimationPose {
    /**
     * @brief Sampled opacity, present when the animation owns this property.
     */
    std::optional<float> opacity_;

    /**
     * @brief Sampled affine transform, present when the animation owns this property.
     */
    std::optional<SkMatrix> transform_;
};

}

#endif
