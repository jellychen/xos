/**
 * @file planar-query.h
 * @brief Evaluates planar control bounds, identity witnesses and nearest spline samples.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PLANAR_QUERY_H
#define TS_SOLID_CURVE_PLANAR_QUERY_H

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Records a signed nearest-point witness in the original spline basis.
 */
struct PlanarClosest {
    /**
     * @brief Native parameter and distance positive to the left of travel.
     */
    double parameter_, signed_distance_;
    /**
     * @brief Fitted position and unit left normal, zero at a singularity.
     */
    glm::dvec2 point_, normal_;
    /**
     * @brief Number of active controls minus one.
     */
    unsigned degree_;
    /**
     * @brief Source indices and matching basis values, populated through the degree.
     */
    std::array<std::size_t, 10> indices_{};
    std::array<double, 10>      basis_{};
    /**
     * @brief True only for an interior smooth unambiguous orthogonal minimum.
     */
    bool analytic_gradient_;
};

/**
 * @brief Finds the signed distance, active controls and gradient eligibility of a planar B-spline.
 * @param controls Borrowed Cartesian control polygon.
 * @param degree Requested degree, at most nine for explicit and periodic curves.
 * @param point Finite query in sketch coordinates.
 * @param periodic Wrap uniform controls across the seam.
 * @param knots Explicit clamped knots or empty for a uniform spline.
 * @param weights Empty or constant positive weights on an explicit curve.
 * @return Nearest sample and derivative data, or no value for invalid or unresolved input.
 */
[[nodiscard]] std::optional<PlanarClosest> BSplineClosest(
    std::span<const glm::dvec2> controls,
    unsigned                    degree,
    glm::dvec2                  point,
    bool                        periodic = false,
    std::span<const double>     knots    = {},
    std::span<const double>     weights  = {});

/**
 * @brief Bounds distance to a convex-hull segment by its control box.
 * @param controls Control points of a line, Bezier or positive-weight conic.
 * @param point Query in the same plane.
 * @return Squared lower bound, zero for an empty span.
 */
[[nodiscard]] double ControlBoxDistanceSquared(
    std::span<const glm::dvec2> controls,
    glm::dvec2                  point) noexcept;

/**
 * @brief Checks that each displaced point still has a unique identity in the same order.
 * @param original Original ordered sketch points.
 * @param moved Updated points in matching order.
 * @param within Positive relative motion allowance.
 * @param work Maximum candidates examined, including each expected match.
 * @return Empty on invalid inputs, false on ambiguity or exhausted candidate allowance.
 */
[[nodiscard]] std::optional<bool> OrderedNearbyPoints(
    std::span<const glm::dvec2> original,
    std::span<const glm::dvec2> moved,
    double                      within,
    std::size_t                 work);

}

#endif
