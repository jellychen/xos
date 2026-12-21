/**
 * @file ring.h
 * @brief Direct construction of Ring geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_RING_H
#define NXR_RENDER_SCENE_PRIMITIVE_RING_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Ring geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<RingGeometry>() or use it by value.
 */
class RingGeometry final : public Geometry {
public:

    /**
     * @brief Create a flat annular sector facing local +Z.
     * @param innerRadius Nonnegative inner radius.
     * @param outerRadius Outer radius greater than innerRadius.
     * @param thetaSegments Number of angular cells, at least three.
     * @param phiSegments Number of radial cells, at least one.
     * @param start First angle from local +X, in radians.
     * @param length Counterclockwise sweep in radians, up to one turn.
     */
    explicit RingGeometry(
        float    innerRadius   = 0.5f,
        float    outerRadius   = 1,
        unsigned thetaSegments = 32,
        unsigned phiSegments   = 1,
        double   start         = 0,
        double   length        = 2 * std::numbers::pi);
};

}  // namespace XOS::Nerion
#endif
