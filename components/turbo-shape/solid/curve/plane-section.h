/**
 * @file plane-section.h
 * @brief Intersects exact rational spline intervals with an oriented plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PLANE_SECTION_H
#define TS_SOLID_CURVE_PLANE_SECTION_H

#include "curve.h"
#include "plane-part.h"

#include "solid/surface/plane.h"

namespace XOS::TS::Solid {

/**
 * @brief Returns the default model distance for coincidence tests.
 * @return Zone radius in model units.
 */
[[nodiscard]] constexpr double ZoneTolerance() noexcept {
    return 1.e-5;
}

/**
 * @brief Contains either a fully coplanar curve or ordered isolated hits and maximal ranges.
 */
struct PlaneSection {
    /**
     * @brief True when the entire queried interval lies in the plane.
     */
    bool in_plane_ = false;
    /**
     * @brief First native parameter for each isolated location.
     */
    std::vector<double> parameters_;
    /**
     * @brief Isolated contacts in plane coordinates, following increasing parameter.
     */
    std::vector<glm::dvec2> points_;
    /**
     * @brief Ordered maximal coplanar portions when the curve is only partly in the plane.
     */
    std::vector<PlanePart> parts_;
};

/**
 * @brief Resolves plane crossings, tangencies and coplanar portions without tessellation.
 * @param curve Continuous positive-weight native spline.
 * @param plane Orthonormal section frame.
 * @param limits Optional ordered interval within the native domain.
 * @return Section including an empty miss, or no value for invalid or unresolved geometry.
 */
[[nodiscard]] std::optional<PlaneSection>
SectionByPlane(const Curve& curve, const PlaneForm& plane, std::optional<glm::dvec2> limits = {});

/**
 * @brief Finds only isolated point contacts with a plane.
 * @param curve Continuous positive-weight native spline.
 * @param plane Orthonormal section frame.
 * @param limits Optional ordered interval within the native domain.
 * @return Local points in curve order or no value on invalid geometry.
 */
[[nodiscard]] std::optional<std::vector<glm::dvec2>>
PlaneCrossings(const Curve& curve, const PlaneForm& plane, std::optional<glm::dvec2> limits = {});

/**
 * @brief Collects isolated contacts across pieces, retaining the first point at a shared end.
 * @param pieces Intervals borrowed for this query, in the desired traversal order.
 * @param plane Orthonormal section frame.
 * @return Ordered unique planar points or no value if any piece is invalid.
 */
[[nodiscard]] std::optional<std::vector<glm::dvec2>> PiecePlaneCrossings(
    std::span<const CurveInterval> pieces,
    const PlaneForm&               plane);

}

#endif
