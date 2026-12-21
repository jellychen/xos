/**
 * @file sphere.h
 * @brief Direct construction of Sphere geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_SPHERE_H
#define NXR_RENDER_SCENE_PRIMITIVE_SPHERE_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build Sphere geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<SphereGeometry>() or use it by value.
 */
class SphereGeometry final : public Geometry {
public:

    /**
     * @brief Create an indexed sphere centered at the origin, with analytic normals and top-down
     * UVs.
     * @param radius Positive distance from the center to the surface.
     * @param widthSegments Number of segments around the equator, at least three.
     * @param heightSegments Number of segments from pole to pole, at least two.
     */
    explicit SphereGeometry(
        float    radius         = 1.0f,
        unsigned widthSegments  = 32,
        unsigned heightSegments = 16);

    /**
     * @brief Create a full or partial sphere with angular clipping.
     * @param radius Positive sphere radius.
     * @param widthSegments Number of azimuth segments.
     * @param heightSegments Number of polar segments.
     * @param phiStart Starting azimuth in radians.
     * @param phiLength Azimuth sweep in radians, up to one turn.
     * @param thetaStart Starting polar angle from local +Y.
     * @param thetaLength Polar sweep in radians, clamped to the south pole.
     */
    explicit SphereGeometry(
        float    radius,
        unsigned widthSegments,
        unsigned heightSegments,
        double   phiStart,
        double   phiLength   = 2 * std::numbers::pi,
        double   thetaStart  = 0,
        double   thetaLength = std::numbers::pi);
};

}  // namespace XOS::Nerion
#endif
