/**
 * @file extrude-options.h
 * @brief Tessellation and bevel settings for an extruded shape.
 */

#ifndef NXR_RENDER_SCENE_EXTRUDE_OPTIONS_H
#define NXR_RENDER_SCENE_EXTRUDE_OPTIONS_H

#include "../core/vec3.h"

#include <functional>

namespace XOS::Nerion {

/**
 * @brief Controls Geometry::Extrude from a flat contour and optional holes.
 * @details The default creates a one-unit solid with rounded bevels. Assign path_ to sweep
 * the contour in a moving frame along a curve. Path sweeps use perpendicular caps and no bevel.
 */
struct ExtrudeOptions {
    /**
     * @brief Distance along local +Z for a straight extrusion.
     */
    float depth_{1};

    /**
     * @brief Number of longitudinal spans for side tessellation.
     */
    unsigned steps_{1};

    /**
     * @brief Enable beveled edges for straight extrusion.
     */
    bool bevel_enabled_{true};

    /**
     * @brief Distance that the bevel extends before and after the straight section.
     */
    float bevel_thickness_{0.2f};

    /**
     * @brief Maximum outward bevel displacement from the original contour.
     */
    float bevel_size_{0.1f};

    /**
     * @brief Planar displacement applied to the entire bevel profile.
     */
    float bevel_offset_{};

    /**
     * @brief Number of longitudinal intervals on each bevel.
     */
    unsigned bevel_segments_{3};

    /**
     * @brief Optional centerline in local units sampled on normalized arc length [0, 1].
     */
    std::function<Vec3(double)> path_;
};

}  // namespace XOS::Nerion
#endif
