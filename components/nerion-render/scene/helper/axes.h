/**
 * @file axes.h
 * @brief Display the positive local X, Y and Z axes.
 */

#ifndef NXR_RENDER_SCENE_HELPER_AXES_H
#define NXR_RENDER_SCENE_HELPER_AXES_H

#include "../../renderable/line.h"

namespace XOS::Nerion {

/**
 * @brief Display the positive local X, Y and Z axes.
 * @details Attach to a Scene with CreateChild<AxesHelper>().
 */
class AxesHelper final : public Line {
public:

    /**
     * @brief Create red, green and blue gradient axes at the local origin.
     * @param size Length of each axis in scene units.
     */
    explicit AxesHelper(float size = 1);

    /**
     * @brief Replace the gradients with three solid axis colors.
     * @param x Positive X tint.
     * @param y Positive Y tint.
     * @param z Positive Z tint.
     * @return This helper for chained edits.
     */
    AxesHelper& SetColors(Color x, Color y, Color z);

private:

    /**
     * @brief Original unscaled length retained for recoloring.
     */
    float size_;
};

}  // namespace XOS::Nerion
#endif
