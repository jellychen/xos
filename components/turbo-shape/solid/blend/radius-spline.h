/**
 * @file radius-spline.h
 * @brief Defines checked radius laws on a normalized edge or tangent chain.
 * @details Adapted from SolidCraft RadiusSpline and SMLib SmBSplineFilletLaw. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RADIUS_SPLINE_H
#define TS_SOLID_BLEND_RADIUS_SPLINE_H

#include "solid/curve/curve.h"

namespace XOS::TS::Solid {

/**
 * @brief Immutable clamped law, optionally tapering to a point at one end.
 */
class RadiusSpline {
public:

    /**
     * @brief Validates a continuous B-spline with a strictly positive interior.
     * @param degree Polynomial degree, one through three.
     * @param knots Full clamped sequence on the unit interval.
     * @param radii Two through one hundred control radii.
     * @return Validated law or no value on an unsafe radius or knot vector.
     */
    [[nodiscard]] static std::optional<RadiusSpline>
    Create(unsigned degree, std::span<const double> knots, std::span<const double> radii);

    /**
     * @brief Fits ordered stations including both endpoints.
     * @param points Increasing normalized position and radius pairs.
     * @param smooth Use cubic pieces with shared Catmull-Rom slopes when possible.
     * @return Validated law or no value if station order, radii or control count is invalid.
     */
    [[nodiscard]] static std::optional<RadiusSpline> Through(
        std::span<const glm::dvec2> points,
        bool                        smooth = false);

    /**
     * @brief Sorts radius stations, retaining the first of coincident picks.
     * @param points Unordered normalized position and radius pairs including both endpoints.
     * @param smooth Request cubic interpolation when there are interior stations.
     * @return Checked law or no value on invalid input.
     */
    [[nodiscard]] static std::optional<RadiusSpline> OfPoints(
        std::span<const glm::dvec2> points,
        bool                        smooth = false);

    /**
     * @brief Borrows the scalar law embedded along the X axis.
     * @return Read-only spline valid for this object's lifetime.
     */
    [[nodiscard]] const Curve& Profile() const& noexcept {
        return profile_;
    }

    /**
     * @brief Prevents a reference escaping a temporary law.
     * @return Unavailable for temporary values.
     */
    const Curve& Profile() const&& = delete;

    /**
     * @brief Locates each control radius by its mean interior knot.
     * @return Normalized Greville positions in control order.
     */
    [[nodiscard]] std::vector<double> Greville() const;

    /**
     * @brief Evaluates the canonical polynomial radius with the position clamped to the chain.
     * @details The mapped Jet follows the homogeneous law and may differ by roundoff.
     * @param position Normalized position.
     * @return Radius or no value for a nonfinite or unresolved position.
     */
    [[nodiscard]] std::optional<double> Evaluate(double position) const noexcept;

    /**
     * @brief Evaluates a mapped section with the native right-hand knot convention using the
     * original parameter scale.
     * @param parameter Bounded curve parameter.
     * @param interval Increasing domain of this edge.
     * @param map Increasing fraction of the full law assigned to this edge.
     * @param reversed Whether the edge parameter runs against the chain.
     * @return Radius, first and second derivatives with respect to the edge parameter, or no value.
     */
    [[nodiscard]] std::optional<glm::dvec3> Jet(
        double     parameter,
        glm::dvec2 interval = {0., 1.},
        glm::dvec2 map      = {0., 1.},
        bool       reversed = false) const noexcept;

    /**
     * @brief Reflects the law without changing the original.
     * @return Law from the opposite end unless a knot span collapses.
     */
    [[nodiscard]] std::optional<RadiusSpline> Reversed() const;

    /**
     * @brief Adds one control radius without changing the profile.
     * @param position New interior knot away from existing knots.
     * @return Refined law or no value if the knot or control budget is invalid.
     */
    [[nodiscard]] std::optional<RadiusSpline> Insert(double position) const;

    /**
     * @brief Drops a control and its nearest interior knot, retaining the end radii.
     * @param index Interior control index.
     * @return Edited law or no value when the deletion is invalid.
     */
    [[nodiscard]] std::optional<RadiusSpline> Remove(std::size_t index) const;

private:

    /**
     * @brief Takes ownership of a validated unit-weight scalar profile.
     * @param profile X coordinates carry the control radii.
     */
    explicit RadiusSpline(Curve&& profile) noexcept;

    /**
     * @brief Native curve used for mapped evaluations and trimming.
     */
    Curve profile_;
};

}

#endif
