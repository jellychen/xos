/**
 * @file planarity.h
 * @brief Measures surface planarity with an unpadded SMLib control box.
 * @details C++20 adaptation of NVIDIA SmSurface and SmPseudoBox. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PLANARITY_H
#define TS_SOLID_QUERY_PLANARITY_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Describes the oriented control box even if the planarity test fails.
 */
struct Planarity {
    /**
     * @brief Center of the box and cross product of its first two basis directions.
     */
    glm::dvec3 point_, normal_;

    /**
     * @brief Half of the shortest side, in model units.
     */
    double deviation_;

    /**
     * @brief True when at least one half-length is below the requested tolerance.
     */
    bool planar_;

    /**
     * @brief True when only the normal direction is thin, excluding lines and points.
     */
    bool regular_;
};

/**
 * @brief Builds a regular sketch frame after checking every Cartesian control.
 * @param surface Native tensor support.
 * @return Midpoint frame or no value when the positive-weight hull is not planar to roundoff.
 */
[[nodiscard]] std::optional<PlaneForm> PlanarTensor(const Surface& surface) noexcept;

/**
 * @brief Applies the untrimmed surface planarity test independently of UV speed.
 * @param surface Plane, tensor or bounded generator with a NURBS representation.
 * @param tolerance Nonnegative world tolerance. The default scales with the box span.
 * @return Box measurements and decision, absent for invalid input or an unusable net.
 * @details The reference may classify a collapsed patch as planar. Check regular_
 * before using the reported normal as a sketch direction.
 */
[[nodiscard]] std::optional<Planarity> SurfacePlanarity(
    const Surface& surface,
    double         tolerance = 1.e-12);

}

#endif
