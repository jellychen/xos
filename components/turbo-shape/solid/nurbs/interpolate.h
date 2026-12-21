/**
 * @file interpolate.h
 * @brief Interpolates ordered spatial points and rectangular U-fast grids.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_INTERPOLATE_H
#define TS_SOLID_NURBS_INTERPOLATE_H

#include "linear-fit.h"
#include "solid/curve/curve.h"
#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Selects sample spacing on each automatically generated unit domain.
 */
enum class Parameterization {
    /**
     * @brief Equal steps between samples.
     */
    UNIFORM,
    /**
     * @brief Steps proportional to Euclidean chord lengths.
     */
    CHORD_LENGTH,
    /**
     * @brief Steps proportional to the square roots of chord lengths.
     */
    CENTRIPETAL
};

/**
 * @brief Borrows a clamped spline basis and its sample parameters for one interpolation.
 */
struct InterpolationAxis {
    /**
     * @brief Target space with one control per sample plus one per prescribed end derivative.
     */
    const Basis& basis_;
    /**
     * @brief Nondecreasing parameters including the exact endpoints of the basis.
     */
    std::span<const double> parameters_;
};

/**
 * @brief Assigns unit-domain parameters to an ordered spatial sequence.
 * @param points At least two finite points in traversal order.
 * @param method Distribution of interior parameters.
 * @return Sample parameters or no value when spacing cannot be determined.
 */
[[nodiscard]] std::optional<std::vector<double>> CurveParameters(
    std::span<const glm::dvec3> points,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Averages the normalized cumulative lengths of noncollapsed grid lines.
 * @param points Rectangular grid indexed by v * width + u.
 * @param width Number of samples in U.
 * @param height Number of samples in V.
 * @param method Spacing rule in both directions.
 * @return U and V parameter sequences or no value on invalid or unresolved data.
 */
[[nodiscard]] std::optional<std::array<std::vector<double>, 2>> SurfaceParameters(
    std::span<const glm::dvec3> points,
    std::size_t                 width,
    std::size_t                 height,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Computes spacing from homogeneous distances without projecting the samples.
 * @param points Ordered finite (wx, wy, wz, w) samples.
 * @param method Distribution rule.
 * @return Unit-domain parameters or no value for an unresolved sequence.
 */
[[nodiscard]] std::optional<std::vector<double>> CurveParameters(
    std::span<const glm::dvec4> points,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Averages normalized cumulative distances in homogeneous coordinates.
 * @param points Finite homogeneous samples in U-fast order.
 * @param width Number of samples in U.
 * @param height Number of samples in V.
 * @param method Distribution rule.
 * @return Unit-domain parameters on both axes or no value on failure.
 */
[[nodiscard]] std::optional<std::array<std::vector<double>, 2>> SurfaceParameters(
    std::span<const glm::dvec4> points,
    std::size_t                 width,
    std::size_t                 height,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Selects the end derivative equations to include in a clamped fit.
 */
enum class CurveEnds {
    /**
     * @brief Constrain only the initial derivative.
     */
    START,
    /**
     * @brief Constrain only the final derivative.
     */
    END,
    /**
     * @brief Constrain both derivatives.
     */
    BOTH
};

/**
 * @brief Builds a clamped space with one extra control per constrained endpoint.
 * @param parameters Ordered finite sample coordinates, including both ends.
 * @param degree Degree from two through sixteen, less than the resulting control count.
 * @param ends Endpoint equations to include.
 * @return Knot space or no value if unsupported.
 */
[[nodiscard]] std::optional<Basis> EndInterpolationBasis(
    std::span<const double> parameters,
    unsigned                degree = 3,
    CurveEnds               ends   = CurveEnds::BOTH);

/**
 * @brief Preserves linear knots and unit-weight controls before checking multiplicity.
 * @param points Ordered Cartesian samples.
 * @param method Automatic parameter generation.
 * @return Raw output, possibly with repeated endpoints, or no value on spacing failure.
 */
[[nodiscard]] std::optional<LinearFit> InterpolateLinear(
    std::span<const glm::dvec3> points,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Interpolates points with two end derivatives on the unit parameter interval.
 * @param points Finite samples. Automatic end estimation needs at least four points.
 * @param start Initial derivative or zero to estimate from the first four points.
 * @param end Final derivative or zero to estimate from the last four points.
 * @param degree Degree from two through sixteen.
 * @param method Automatic parameter generation.
 * @return Native candidate or no value for an invalid or singular system.
 */
[[nodiscard]] std::optional<Curve> InterpolateWithDerivatives(
    std::span<const glm::dvec3> points,
    const glm::dvec3&           start,
    const glm::dvec3&           end,
    unsigned                    degree = 3,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Interpolates points with two end directions scaled by the polygon length.
 * @param points Finite samples. Automatic end estimation needs at least four points.
 * @param start Initial direction or zero to estimate from the first four points.
 * @param end Final direction or zero to estimate from the last four points.
 * @param degree Degree from two through sixteen.
 * @param method Automatic parameter generation.
 * @return Native candidate or no value for an invalid or singular system.
 */
[[nodiscard]] std::optional<Curve> InterpolateWithTangents(
    std::span<const glm::dvec3> points,
    const glm::dvec3&           start,
    const glm::dvec3&           end,
    unsigned                    degree = 3,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Fits both end derivatives with prescribed parameters and knots.
 * @param points Ordered Cartesian samples.
 * @param axis Clamped space with two controls more than samples.
 * @param start Initial Cartesian derivative in native parameter units.
 * @param end Final Cartesian derivative in native parameter units.
 * @return Native candidate or no value for an invalid or singular system.
 */
[[nodiscard]] std::optional<Curve> InterpolateWithDerivativesAt(
    std::span<const glm::dvec3> points,
    InterpolationAxis           axis,
    const glm::dvec3&           start,
    const glm::dvec3&           end);

/**
 * @brief Fits one end derivative with prescribed parameters and knots.
 * @param points Ordered Cartesian samples.
 * @param axis Clamped space with one control more than samples.
 * @param side Either START or END.
 * @param derivative Prescribed Cartesian derivative in native parameter units.
 * @return Native candidate or no value for an invalid or singular system.
 */
[[nodiscard]] std::optional<Curve> InterpolateWithDerivativeAt(
    std::span<const glm::dvec3> points,
    InterpolationAxis           axis,
    CurveEnds                   side,
    const glm::dvec3&           derivative);

/**
 * @brief Fits both end derivatives with prescribed parameters and knots.
 * @param points Ordered homogeneous samples.
 * @param axis Clamped space with two controls more than samples.
 * @param start Initial homogeneous derivative in native parameter units.
 * @param end Final homogeneous derivative in native parameter units.
 * @return Native candidate or no value for an invalid or singular system.
 */
[[nodiscard]] std::optional<Curve> InterpolateWithDerivativesAt(
    std::span<const glm::dvec4> points,
    InterpolationAxis           axis,
    const glm::dvec4&           start,
    const glm::dvec4&           end);

/**
 * @brief Fits one end derivative with prescribed parameters and knots.
 * @param points Ordered homogeneous samples.
 * @param axis Clamped space with one control more than samples.
 * @param side Either START or END.
 * @param derivative Prescribed homogeneous derivative in native parameter units.
 * @return Native candidate or no value for an invalid or singular system.
 */
[[nodiscard]] std::optional<Curve> InterpolateWithDerivativeAt(
    std::span<const glm::dvec4> points,
    InterpolationAxis           axis,
    CurveEnds                   side,
    const glm::dvec4&           derivative);

/**
 * @brief Checks Cartesian position only at the supplied interpolation stations.
 * @param curve Raw candidate, never modified.
 * @param parameters Strictly increasing native parameters spanning the full domain.
 * @param points Input Cartesian positions.
 * @param tolerance Maximum station displacement in model units.
 * @return False for invalid weights, mismatched end support or an inconclusive bound.
 */
[[nodiscard]] bool IsInterpolationWithin(
    const Curve&                curve,
    std::span<const double>     parameters,
    std::span<const glm::dvec3> points,
    double                      tolerance) noexcept;

/**
 * @brief Checks Cartesian position only at the supplied interpolation stations.
 * @param curve Raw candidate, never modified.
 * @param parameters Strictly increasing native parameters spanning the full domain.
 * @param points Input homogeneous positions with positive weights.
 * @param tolerance Maximum station displacement in model units.
 * @return False for invalid weights, mismatched end support or an inconclusive bound.
 */
[[nodiscard]] bool IsInterpolationWithin(
    const Curve&                curve,
    std::span<const double>     parameters,
    std::span<const glm::dvec4> points,
    double                      tolerance) noexcept;

/**
 * @brief Builds a global interpolating spline using averaged interior knots.
 * @param points Ordered spatial samples.
 * @param degree Polynomial degree from one to sixteen, below the sample count.
 * @param method Distribution of sample parameters.
 * @return Interpolant or no value on invalid data or numerical failure.
 */
[[nodiscard]] std::optional<Curve> InterpolateCurve(
    std::span<const glm::dvec3> points,
    unsigned                    degree = 3,
    Parameterization            method = Parameterization::CHORD_LENGTH);

/**
 * @brief Interpolates a rectangular grid by solving first along U and then V.
 * @param points Rectangular grid indexed by v * width + u.
 * @param width Number of samples in U.
 * @param height Number of samples in V.
 * @param uDegree U degree from one to sixteen and less than width.
 * @param vDegree V degree from one to sixteen and less than height.
 * @param method Spacing rule in both directions.
 * @return Tensor patch or an empty handle on invalid data or numerical failure.
 */
[[nodiscard]] Surface InterpolateSurface(
    std::span<const glm::dvec3> points,
    std::size_t                 width,
    std::size_t                 height,
    unsigned                    uDegree = 3,
    unsigned                    vDegree = 3,
    Parameterization            method  = Parameterization::CHORD_LENGTH);

/**
 * @brief Interpolates Cartesian samples in a specified curve space.
 * @param points Ordered spatial points.
 * @param axis Prescribed basis and sample positions.
 * @return Interpolating curve or no value on inconsistent or singular input.
 */
[[nodiscard]] std::optional<Curve> InterpolateCurveAt(
    std::span<const glm::dvec3> points,
    InterpolationAxis           axis);

/**
 * @brief Interpolates a Cartesian grid in a specified tensor space.
 * @param points U-fast spatial grid.
 * @param u Prescribed U basis and positions.
 * @param v Prescribed V basis and positions.
 * @return Interpolating patch or an empty handle on inconsistent or singular input.
 */
[[nodiscard]] Surface
InterpolateSurfaceAt(std::span<const glm::dvec3> points, InterpolationAxis u, InterpolationAxis v);

/**
 * @brief Interpolates homogeneous samples in a specified curve space.
 * @param points Ordered weighted coordinates (xw, yw, zw, w).
 * @param axis Prescribed basis and sample positions.
 * @return Interpolating curve or no value on inconsistent or singular input.
 */
[[nodiscard]] std::optional<Curve> InterpolateCurveAt(
    std::span<const glm::dvec4> points,
    InterpolationAxis           axis);

/**
 * @brief Interpolates a homogeneous grid in a specified tensor space.
 * @param points U-fast weighted coordinates (xw, yw, zw, w).
 * @param u Prescribed U basis and positions.
 * @param v Prescribed V basis and positions.
 * @return Interpolating patch or an empty handle on inconsistent or singular input.
 */
[[nodiscard]] Surface
InterpolateSurfaceAt(std::span<const glm::dvec4> points, InterpolationAxis u, InterpolationAxis v);

}

#endif
