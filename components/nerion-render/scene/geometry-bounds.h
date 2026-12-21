/**
 * @file geometry-bounds.h
 * @brief Axis-aligned bound of immutable positions in geometry-local space.
 */

#ifndef NXR_RENDER_SCENE_GEOMETRY_BOUNDS_H
#define NXR_RENDER_SCENE_GEOMETRY_BOUNDS_H

#include "../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Conservative local extent shared by every rigid instance of a geometry range.
 */
struct GeometryBounds {
    /**
     * @brief Componentwise minimum vertex position.
     */
    Vec3 minimum_;

    /**
     * @brief Componentwise maximum vertex position.
     */
    Vec3 maximum_;

    /**
     * @brief Interior point used to bypass support tests for boxes that touch the View.
     */
    Vec3 center_;
};

}  // namespace XOS::Nerion
#endif
