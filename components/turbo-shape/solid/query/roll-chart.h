/**
 * @file roll-chart.h
 * @brief Retains analytic and polar frames of a cylindrical fillet.
 * @details Adapted from NVIDIA USD BRep SmCone and SmPolarConversion. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_ROLL_CHART_H
#define TS_SOLID_QUERY_ROLL_CHART_H

#include "line-hit.h"
#include "surface-pair.h"

#include "solid/surface/plane.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Analytic chart of a linear U by circular V tensor with both parameters in the unit
 * interval.
 */
struct RollChart {
    /**
     * @brief Cylinder frame and independent frame of the first circular section used for polar
     * inversion.
     */
    PlaneForm cylinder_, polar_;

    /**
     * @brief Unit direction of increasing U, as stored by the analytic placement.
     */
    glm::dvec3 axis_;

    /**
     * @brief Cylinder radius, generator length and positive angular span in degrees from the first
     * axis.
     */
    double radius_, length_, degrees_;

    /**
     * @brief Preserves the original generator on the analytic wall of an unequal fillet pair.
     * @param wall Wall used for topology and edge checks.
     * @return Immutable axial surface or an empty handle on invalid placement.
     */
    [[nodiscard]] Surface Bind(const AxialForm& wall) const;

    /**
     * @brief Reads the fit retained on an unmodified cylindrical wall.
     * @param wall Surface owning the fit.
     * @return Borrowed chart or null for ordinary surfaces.
     */
    [[nodiscard]] static const RollChart* Find(const Surface& wall) noexcept;

    /**
     * @brief Revolves the clipped analytic line in the fitted frame.
     * @param low Lower normalized generator coordinate.
     * @param high Upper normalized generator coordinate.
     * @param swap Keep the generator in U during the original intersection solve.
     * @return Tensor over the requested interval or an empty handle.
     */
    [[nodiscard]] Surface Trim(double low, double high, bool swap = false) const;

    /**
     * @brief Checks compatibility with a bounded linear by quadratic cylindrical chart.
     * @param net Rational control net.
     * @return True when the required six controls and chart data are present.
     */
    [[nodiscard]] bool Supports(const Tensor& net) const noexcept;

    /**
     * @brief Evaluates the analytic position with the polar coordinate of the original first row.
     * @param net Compatible cylindrical tensor.
     * @param uv Bounded generator and circular coordinates.
     * @return Cartesian position in model units.
     */
    [[nodiscard]] glm::dvec3 Point(const Tensor& net, glm::dvec2 uv) const noexcept;
};

/**
 * @brief Solves a common normal between two cylindrical rolls in their original frames.
 * @param first First tensor seed and bounds.
 * @param second Second tensor seed and bounds.
 * @param a Analytic position and polar frame of the first surface.
 * @param b Analytic position and polar frame of the second surface.
 * @return Local normal pair or no value on failure.
 */
[[nodiscard]] std::optional<SurfacePairHit> SolveRollPair(
    const SurfaceSeed& first,
    const SurfaceSeed& second,
    const RollChart&   a,
    const RollChart&   b) noexcept;

/**
 * @brief Intersects a bounded generator in its original unit interval.
 * @param surface Tensor representation of the target roll.
 * @param chart Analytic frame for position evaluation.
 * @param origin First point of the generator.
 * @param derivative Change over the whole unit interval.
 * @param tolerance Positive model-space distance.
 * @return Isolated crossing in the original parameter or no value on ambiguity or failure.
 */
[[nodiscard]] std::optional<LineHit> IntersectRollSegment(
    const Surface&   surface,
    const RollChart& chart,
    glm::dvec3       origin,
    glm::dvec3       derivative,
    double           tolerance);

}

#endif
