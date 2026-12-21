/**
 * @file torus.h
 * @brief Direct construction of Torus geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_TORUS_H
#define NXR_RENDER_SCENE_PRIMITIVE_TORUS_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Torus geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<TorusGeometry>() or use it by value.
 */
class TorusGeometry final : public Geometry {
public:

    /**
     * @brief Sweep a round cross section around a circle in the XY plane.
     * @param radius Positive distance to the center of the cross section.
     * @param tubeRadius Positive cross-section radius.
     * @param radialSegments Number of segments around the tube.
     * @param tubularSegments Number of segments around the torus arc.
     * @param arc Sweep from local +X in radians, up to one turn.
     * @param thetaStart First cross-section angle in radians.
     * @param thetaLength Angular extent of the cross section in radians.
     */
    explicit TorusGeometry(
        float    radius          = 1,
        float    tubeRadius      = 0.4f,
        unsigned radialSegments  = 12,
        unsigned tubularSegments = 48,
        double   arc             = 2 * std::numbers::pi,
        double   thetaStart      = 0,
        double   thetaLength     = 2 * std::numbers::pi);
};

}  // namespace XOS::Nerion
#endif
