/**
 * @file line-segment.h
 * @brief Packed endpoint attributes for one GPU-instanced wide line segment.
 */

#ifndef NXR_RENDER_RENDERABLE_LINE_SEGMENT_H
#define NXR_RENDER_RENDERABLE_LINE_SEGMENT_H

#include "../core/color.h"
#include "../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Describe a segment with optional linear endpoint tints.
 * @details The geometry constructor computes cumulative distances in submission order.
 */
struct LineSegment {
    /**
     * @brief Local-space endpoints in traversed order.
     */
    Vec3 start_;
    Vec3 end_;

    /**
     * @brief Linear RGBA tints multiplied by the wide line material.
     */
    Color start_color_{1, 1, 1, 1};
    Color end_color_{1, 1, 1, 1};

    /**
     * @brief Cumulative local-space distances cached once for dashed drawing.
     */
    float start_distance_{};
    float end_distance_{};

    /**
     * @brief Adjacent positions for a continuous path's screen-space joins.
     * @details Each presence flag occupies the fourth component of its GPU vertex attribute.
     *          Independent segments and open path endpoints leave the respective flag at zero.
     */
    Vec3  previous_;
    float has_previous_{};
    Vec3  next_;
    float has_next_{};
};

static_assert(sizeof(LineSegment) == 24 * sizeof(float));

}  // namespace XOS::Nerion
#endif
