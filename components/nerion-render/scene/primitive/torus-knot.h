/**
 * @file torus-knot.h
 * @brief Direct construction of TorusKnot geometry.
 */

#ifndef NXR_RENDER_SCENE_PRIMITIVE_TORUS_KNOT_H
#define NXR_RENDER_SCENE_PRIMITIVE_TORUS_KNOT_H

#include "../geometry.h"

namespace XOS::Nerion {

/**
 * @brief Build TorusKnot geometry directly for a scene node.
 * @details Retain the geometry with std::make_shared<TorusKnotGeometry>() or use it by value.
 */
class TorusKnotGeometry final : public Geometry {
public:

    /**
     * @brief Sweep a round tube along a torus knot centered at the origin.
     * @param radius Positive radius of the torus curve.
     * @param tubeRadius Positive radius of the swept cross section.
     * @param tubularSegments Number of closed segments along the curve, at least three.
     * @param radialSegments Number of segments around each tube section, at least three.
     * @param p Positive winding count around the torus axis.
     * @param q Positive winding count around the torus cross section.
     * @throws std::invalid_argument If a dimension, winding count or segment count is invalid.
     * @throws std::length_error If the tessellation exceeds the indexed draw range.
     * @details Coprime winding counts traverse the curve once. For example,
     * `Geometry::TorusKnot(1.5f, 0.5f, 200, 16)` creates the stock (2, 3) knot.
     */
    explicit TorusKnotGeometry(
        float    radius          = 1.0f,
        float    tubeRadius      = 0.4f,
        unsigned tubularSegments = 64,
        unsigned radialSegments  = 8,
        unsigned p               = 2,
        unsigned q               = 3);
};

}  // namespace XOS::Nerion
#endif
