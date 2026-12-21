/**
 * @file joints.h
 * @brief Edits spline continuity and degree using inverse knot insertion.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_JOINTS_H
#define TS_SOLID_CURVE_JOINTS_H

#include "curve.h"
#include "uv-spline.h"

namespace XOS::TS::Solid {

/**
 * @brief Stores a spline edit and the maximum displacement charged to a native parameter.
 */
struct CurveChange {
    /**
     * @brief Result with original endpoints.
     */
    Curve curve_;
    /**
     * @brief Upper bound on point displacement in model units.
     */
    double bound_;
};

/**
 * @brief Protects a native parameter during global knot removal.
 */
struct KnotConstraint {
    /**
     * @brief Specifies which local support interval must remain untouched.
     */
    enum class Kind : unsigned {
        /**
         * @brief Preserve the curve point.
         */
        POINT = 1,
        /**
         * @brief Preserve the first derivative.
         */
        DERIVATIVE = 2,
        /**
         * @brief Protect the point and first derivative.
         */
        BOTH = 3
    };

    /**
     * @brief Native curve parameter and requested constraint.
     */
    double parameter_;
    Kind   kind_ = Kind::BOTH;
};

/**
 * @brief Computes the unscaled SMLib residual for removing one copy.
 * @param curve Continuous clamped positive-weight curve.
 * @param t Exact interior knot.
 * @return Homogeneous residual or no value when the knot is missing or invalid.
 */
[[nodiscard]] std::optional<double> KnotRemovalError(const Curve& curve, double t) noexcept;

/**
 * @brief Attempts consecutive copies at one knot with the SMLib per-pass test.
 * @param curve Continuous clamped positive-weight curve.
 * @param t Interior parameter, with exact knot matching.
 * @param copies Maximum number of copies to remove.
 * @param tolerance Nonnegative native tolerance for each attempt.
 * @param removed Optional destination for the accepted count, zero on failure.
 * @return Raw candidate, possibly unchanged, or no value for invalid input.
 */
[[nodiscard]] std::optional<Curve> RemoveKnot(
    const Curve& curve,
    double       t,
    unsigned     copies,
    double       tolerance,
    unsigned*    removed = nullptr);

/**
 * @brief Removes knots in increasing residual order using the SMLib per-span budget.
 * @param curve Continuous clamped positive-weight curve.
 * @param tolerance Finite nonnegative native tolerance.
 * @return Raw candidate or no value on failure. Check Cartesian displacement before editing.
 */
[[nodiscard]] std::optional<Curve> RemoveKnots(const Curve& curve, double tolerance);

/**
 * @brief Removes knots outside the support of point and tangent constraints.
 * @param curve Continuous clamped positive-weight curve.
 * @param constraints Borrowed constraints in the native parameter domain.
 * @param tolerance Finite nonnegative native tolerance.
 * @return Raw candidate or no value for invalid input or failed computation.
 */
[[nodiscard]] std::optional<Curve> RemoveKnotsConstrained(
    const Curve&                    curve,
    std::span<const KnotConstraint> constraints,
    double                          tolerance);

/**
 * @brief Attempts one native removal per copy at each original full interior joint.
 * @param curve Continuous clamped positive-weight curve.
 * @param tolerance Finite nonnegative tolerance applied independently to each removal.
 * @return Raw candidate or no value for invalid input. Displacements can accumulate.
 */
[[nodiscard]] std::optional<Curve> RemoveSmoothJoints(const Curve& curve, double tolerance);

/**
 * @brief Verifies a removal candidate against all original parameter spans.
 * @details Checks point and derivative constraints at both parameter limits without editing.
 * @param curve Original clamped positive-weight input.
 * @param candidate Same-degree curve with a subset of the input knots.
 * @param tolerance Finite nonnegative displacement bound in model units.
 * @param constraints Optional original parameters to verify with the native point and jet
 * evaluator.
 * @return False for failed constraints, incompatible geometry or an inconclusive bound.
 */
[[nodiscard]] bool IsKnotRemovalWithin(
    const Curve&                    curve,
    const Curve&                    candidate,
    double                          tolerance,
    std::span<const KnotConstraint> constraints = {}) noexcept;

/**
 * @brief Removes redundant knot copies while bounding motion of the positive-weight curve.
 * @param curve Clamped spatial spline.
 * @param tolerance Finite nonnegative distance budget.
 * @return Edited curve and motion bound, or no value for invalid input.
 */
[[nodiscard]] std::optional<CurveChange> WithoutSmoothJoints(const Curve& curve, double tolerance);

/**
 * @brief Raises the degree without changing native parameter intervals.
 * @details Very short spans may amplify roundoff. Check the result before editing a body.
 * @param curve Clamped positive-weight spline.
 * @param degree Requested degree from the original through sixteen.
 * @return Elevated spline or no value if unsupported.
 */
[[nodiscard]] std::optional<Curve> ElevateDegree(const Curve& curve, unsigned degree);

/**
 * @brief Returns the unmodified elevation only if the displacement bound holds over every span.
 * @param curve Clamped positive-weight input.
 * @param degree Absolute target degree through sixteen.
 * @param tolerance Positive maximum displacement in model units.
 * @return Verified elevation or no value if the bound cannot be proved.
 */
[[nodiscard]] std::optional<Curve>
ElevateDegreeChecked(const Curve& curve, unsigned degree, double tolerance);

/**
 * @brief Attempts one SMLib degree reduction of a clamped positive-weight curve.
 * @details The native residual is homogeneous for rational data. Check shape and weights before
 * use.
 * @param curve Curve with continuous interior knots.
 * @param tolerance Finite nonnegative tolerance passed to the reference recurrence.
 * @param error Optional destination for the largest charged residual, including a rejected attempt.
 * @return Raw reduced spline or no value if invalid, unsupported or over budget.
 */
[[nodiscard]] std::optional<Curve>
ReduceDegreeOnce(const Curve& curve, double tolerance, double* error = nullptr);

/**
 * @brief Repeatedly lowers the degree while the SMLib tolerance budget remains.
 * @param curve Clamped continuous positive-weight input.
 * @param tolerance Finite nonnegative tolerance for the complete operation.
 * @return Last accepted curve, including the original when no step succeeds, or no value on invalid
 * input.
 */
[[nodiscard]] std::optional<Curve> ReduceDegree(const Curve& curve, double tolerance);

/**
 * @brief Accepts a single reduction only when its Cartesian displacement is certified.
 * @param curve Clamped continuous positive-weight input.
 * @param tolerance Positive maximum displacement in model units.
 * @return Unmodified reduced curve or no value on refusal or uncertainty.
 */
[[nodiscard]] std::optional<Curve> ReduceDegreeOnceChecked(const Curve& curve, double tolerance);

/**
 * @brief Verifies the entire repeated reduction against the original curve.
 * @param curve Clamped continuous positive-weight input.
 * @param tolerance Positive maximum displacement in model units.
 * @return Unmodified candidate, possibly unchanged, or no value on failure or uncertainty.
 */
[[nodiscard]] std::optional<Curve> ReduceDegreeChecked(const Curve& curve, double tolerance);

/**
 * @brief Reduces a clamped planar polynomial spline by one degree without a distance limit.
 * @param spline Planar spline of degree at least two.
 * @return Reduced spline or no value for unsupported input.
 */
[[nodiscard]] std::optional<UVSpline> DegreeReduced(const UVSpline& spline);

}

#endif
