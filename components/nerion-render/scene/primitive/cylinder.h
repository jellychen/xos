/**
 * @file cylinder.h
 * @brief Direct construction of Cylinder geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_CYLINDER_H
#define NXR_RENDER_SCENE_PRIMITIVE_CYLINDER_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Cylinder geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<CylinderGeometry>() or use it by value.
 */
class CylinderGeometry final : public Geometry {
public:

    /**
     * @brief Create a full or partial cylinder or tapered frustum about local Y.
     * @param radiusTop Nonnegative upper radius.
     * @param radiusBottom Nonnegative lower radius. At least one radius must be positive.
     * @param height Positive full height along Y.
     * @param radialSegments Number of angular segments, at least three.
     * @param heightSegments Number of vertical cells.
     * @param openEnded Omit both caps when true.
     * @param start Initial angle around Y in radians.
     * @param length Sweep in radians, up to one turn.
     */
    explicit CylinderGeometry(
        float    radiusTop      = 1,
        float    radiusBottom   = 1,
        float    height         = 1,
        unsigned radialSegments = 32,
        unsigned heightSegments = 1,
        bool     openEnded      = false,
        double   start          = 0,
        double   length         = 2 * std::numbers::pi);
};

}  // namespace XOS::Nerion
#endif
