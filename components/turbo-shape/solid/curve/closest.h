/**
 * @file closest.h
 * @brief Local projections and closest-point queries over rational splines.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib and SolidCore geometry. See
 * solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CLOSEST_H
#define TS_SOLID_CURVE_CLOSEST_H

#include "curve.h"

namespace XOS::TS::Solid {

/**
 * @brief A point on the original spline in its native parameterization.
 */
struct CurvePoint {
    /**
     * @brief World position.
     */
    glm::dvec3 point_;
    /**
     * @brief Native parameter and unsigned Euclidean distance.
     */
    double parameter_, distance_;
};

/**
 * @brief Operation used by the bounded local curve solver.
 */
enum class CurveExtremumMode {
    /**
     * @brief Search toward a local minimum and accept bounded endpoints.
     */
    Minimum,
    /**
     * @brief Reverse the step direction to search toward a local maximum.
     */
    Maximum,
    /**
     * @brief Require a stationary gap without accepting a boundary escape.
     */
    Normal
};

/**
 * @brief Finds a local stationary point from one seed without a global search.
 * @param curve Continuous spline borrowed for this call.
 * @param target Cartesian test point in model units.
 * @param seed Initial native parameter, clamped to the search interval.
 * @param mode Requested local operation.
 * @param range Optional subinterval of the native domain.
 * @return Local solution or no value for invalid data or nonconvergence.
 */
[[nodiscard]] std::optional<CurvePoint> LocalCurvePoint(
    const Curve&              curve,
    glm::dvec3                target,
    double                    seed,
    CurveExtremumMode         mode  = CurveExtremumMode::Minimum,
    std::optional<glm::dvec2> range = {}) noexcept;

/**
 * @brief Outcome of a full-domain projection, including errors building the curve cache.
 */
struct CurveProjection {
    /**
     * @brief True if the search completed, including a completed search with no candidate.
     */
    bool completed_;

    /**
     * @brief Best point when the search found a solution.
     */
    std::optional<CurvePoint> point_;
};

/**
 * @brief Projects a point while distinguishing an empty result from a failed search.
 * @param curve Continuous positive-weight spline.
 * @param target Finite Cartesian test point.
 * @return Completion status and optional closest point.
 */
[[nodiscard]] CurveProjection ProjectCurvePoint(const Curve& curve, glm::dvec3 target);

/**
 * @brief Returns the closest point selected by a full-domain projection.
 * @param curve Bounded spatial spline with continuous interior knots.
 * @param target Finite query in model units.
 * @return Closest point in the native domain or no value on invalid or unresolved input.
 */
[[nodiscard]] std::optional<CurvePoint> ClosestPoint(const Curve& curve, glm::dvec3 target);

}

#endif
