/**
 * @file point-vertex.h
 * @brief Compact, immutable point attributes used directly by the graphics backends.
 */

#ifndef NXR_RENDER_RENDERABLE_POINT_VERTEX_H
#define NXR_RENDER_RENDERABLE_POINT_VERTEX_H

#include "../core/color.h"
#include "../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Position and optional linear RGBA tint for one point sprite.
 */
struct PointVertex {
    /**
     * @brief Position relative to the Points node.
     */
    Vec3 position_;

    /**
     * @brief Linear RGBA multiplied into the material when vertex colors are enabled.
     */
    Color color_{1, 1, 1, 1};
};

static_assert(sizeof(PointVertex) == 7 * sizeof(float));

}  // namespace XOS::Nerion
#endif
