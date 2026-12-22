/**
 * @file meridian.h
 * @brief Analytic meridian construction shared by axis tests and trimming.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_MERIDIAN_H
#define TS_SOLID_QUERY_MERIDIAN_H

#include "axis-match.h"

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Symmetric meridians lie in one cutting plane.
 */
struct Meridian {
    /**
     * @brief Base point or centre, and two axes for a circular meridian.
     */
    glm::dvec3 origin_{}, x_{}, y_{};

    /**
     * @brief Radius for a circle, absent for a line.
     */
    std::optional<double> radius_;

    /**
     * @brief True for a cone ray clipped at its apex.
     */
    bool ray_ = false;
};

/**
 * @brief Eight corners of a selected body's world box.
 */
using AxisExtent = std::array<glm::dvec3, 8>;

/**
 * @brief Collects the corners of the tight solid box.
 * @param body Immutable source.
 * @return Corners or no value on a failed bound.
 */
[[nodiscard]] std::optional<AxisExtent> AxisCorners(const Body& body);

/**
 * @brief Constructs the analytic meridians when the cutting plane contains the axis.
 * @param s Analytic support.
 * @param o Plane origin.
 * @param n Unit plane normal.
 * @param extent Body box corners.
 * @param tol Positive distance tolerance.
 * @param out Receives up to two meridians.
 * @return Number of valid meridians or zero on a miss.
 */
[[nodiscard]] unsigned Meridians(
    const FaceSurface&       s,
    glm::dvec3               o,
    glm::dvec3               n,
    const AxisExtent&        extent,
    double                   tol,
    std::array<Meridian, 2>& out) noexcept;
}
}

#endif
