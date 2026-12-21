/**
 * @file cone.h
 * @brief Direct construction of Cone geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_CONE_H
#define NXR_RENDER_SCENE_PRIMITIVE_CONE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Cone geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<ConeGeometry>() or use it by value.
 */
class ConeGeometry final : public Geometry {
public:

    /**
     * @brief Create a cone by closing the upper radius of a cylinder.
     * @param radius Positive base radius.
     * @param height Positive total height along Y.
     * @param radialSegments Number of angular segments.
     * @param heightSegments Number of vertical cells.
     * @param openEnded Omit the base when true.
     * @param start Initial angle around Y in radians.
     * @param length Sweep in radians, up to one turn.
     */
    explicit ConeGeometry(
        float    radius         = 1,
        float    height         = 1,
        unsigned radialSegments = 32,
        unsigned heightSegments = 1,
        bool     openEnded      = false,
        double   start          = 0,
        double   length         = 2 * std::numbers::pi);
};

}  // namespace XOS::Nerion
#endif
