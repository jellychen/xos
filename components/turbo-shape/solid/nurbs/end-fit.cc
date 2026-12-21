/**
 * @file end-fit.cc
 * @brief Interpolates Cartesian and homogeneous curves with prescribed end conditions.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "interpolate.h"

#include "homogeneous.h"
#include "interpolation-system.h"

#include <utility>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Pole  = glm::dvec4;

/**
 * @brief Checks an ordered sequence before accessing its endpoints.
 * @param values Native sample parameters.
 * @return True for a finite nonempty interval with nondecreasing interior values.
 */
bool Ordered(std::span<const double> values) noexcept {
    return values.size() >= 2 && values.front() < values.back() &&
           std::ranges::all_of(
               values, [](double t) { return std::isfinite(t); }) &&
           std::ranges::is_sorted(values);
}

/**
 * @brief Fills the two difference rows and interpolating right-hand side without a point copy.
 * @param points Input samples in parameter order.
 * @param axis Clamped basis and sample parameters.
 * @param start Beginning derivative or null for an unconstrained start.
 * @param end Ending derivative or null for an unconstrained end.
 * @param automatic Use the unit-domain bandwidth and scaling.
 * @return Solved homogeneous controls or an empty vector on failure.
 */
template <class Vector>
std::vector<Pole> EndControls(
    std::span<const Vector> points,
    InterpolationAxis       axis,
    const Vector*           start,
    const Vector*           end,
    bool                    automatic) {
    const auto& basis = axis.basis_;
    const auto  p     = basis.Degree();
    const auto  n     = basis.Count() - 1;
    const auto  knots = basis.Knots();
    const auto  u     = axis.parameters_;
    if (p < 2 || points.size() != u.size() ||
        points.size() + (start != nullptr) + (end != nullptr) != n + 1 || !basis.IsClamped() ||
        !Ordered(u) || u.front() != knots[p] || u.back() != knots[n + 1]) {
        return {};
    }
    const auto        band = !automatic && start && end && 2 * p <= n ? p : p - 1;
    std::vector<Pole> net;
    net.reserve(n + 1);
    const auto append = [&](const Vector& value) {
        if constexpr (Vector::length() == 3) {
            net.emplace_back(value, 1.);
        } else {
            net.push_back(value);
        }
    };
    append(points.front());
    if (start) {
        const double factor = (automatic ? knots[p + 1] : knots[p + 1] - knots[1]) / p;
        append(factor * *start);
    }
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        append(points[i]);
    }
    if (end) {
        const double factor = ((automatic ? 1. : knots[n + p]) - knots[n]) / p;
        append(factor * *end);
    }
    append(points.back());
    std::vector<double> matrix;
    if (!Detail::SolveAxis<Vector>(axis, start != nullptr, end != nullptr, band, matrix, net, 1)) {
        return {};
    }
    return net;
}

/**
 * @brief Converts a prescribed system into an owned result only after a successful solve.
 * @param points Borrowed samples.
 * @param axis Native parameters and basis.
 * @param start Initial derivative or null.
 * @param end Final derivative or null.
 * @return Interpolating curve or no value.
 */
template <class Vector>
std::optional<Curve> PrescribedEnds(
    std::span<const Vector> points,
    InterpolationAxis       axis,
    const Vector*           start,
    const Vector*           end) {
    if (!start && !end) {
        return {};
    }
    auto controls = EndControls(points, axis, start, end, false);
    if (controls.empty()) {
        return {};
    }
    return Curve::Adopt(Basis(axis.basis_), std::move(controls));
}

/**
 * @brief Estimates an omitted derivative from the reference four-point cubic.
 * @param points Complete spatial sequence.
 * @param last Select the ending cubic.
 * @param value Receives the unscaled derivative.
 * @return False for insufficient samples or an unusable cubic.
 */
bool EstimateEnd(std::span<const Point> points, bool last, Point& value) {
    if (points.size() < 4) {
        return false;
    }
    const auto cubic = InterpolateCurve(last ? points.last(4) : points.first(4), 3);
    if (!cubic) {
        return false;
    }
    const auto jet = cubic->Jet(last ? 1. : 0., 1, last);
    if (!jet) {
        return false;
    }
    value = (*jet)[1];
    return true;
}

/**
 * @brief Applies N_VectorNormalizeRef followed by polygon length scaling.
 * @param direction Vector to convert in place.
 * @param length Total chord length.
 * @return True if normalization and scaling are finite.
 */
bool ScaleEnd(Point& direction, double length) noexcept {
    const double magnitude = glm::length(direction);
    if (!Detail::SafeQuotient(1., magnitude)) {
        return false;
    }
    direction *= 1. / magnitude;
    direction *= length;
    return Detail::Finite(direction);
}

/**
 * @brief Generates unit parameters and two endpoint equations for the native band solve.
 * @param points Spatial input samples.
 * @param start Initial derivative or direction.
 * @param end Ending derivative or direction.
 * @param degree Requested degree.
 * @param method Spacing rule.
 * @param tangents Normalize both directions before the solve.
 * @return Curve or no value on failure.
 */
std::optional<Curve> AutomaticEnds(
    std::span<const Point> points,
    Point                  start,
    Point                  end,
    unsigned               degree,
    Parameterization       method,
    bool                   tangents) {
    if (degree < 2 || degree > 16 || points.size() < 2 || points.size() > (1u << 18) - degree - 3 ||
        degree > points.size() + 1 || !Detail::Finite(start) || !Detail::Finite(end)) {
        return {};
    }
    const bool estimateStart = start == Point(0.), estimateEnd = end == Point(0.);
    if ((estimateStart && !EstimateEnd(points, false, start)) ||
        (estimateEnd && !EstimateEnd(points, true, end))) {
        return {};
    }
    if (tangents || estimateStart || estimateEnd) {
        double length = 0.;
        for (std::size_t i = 1; i < points.size(); ++i) {
            length += glm::distance(points[i - 1], points[i]);
        }
        if (((tangents || estimateStart) && !ScaleEnd(start, length)) ||
            ((tangents || estimateEnd) && !ScaleEnd(end, length))) {
            return {};
        }
    }
    const auto parameters = CurveParameters(points, method);
    if (!parameters) {
        return {};
    }
    auto basis = EndInterpolationBasis(*parameters, degree);
    if (!basis) {
        return {};
    }
    auto controls = EndControls(points, {*basis, *parameters}, &start, &end, true);
    if (controls.empty()) {
        return {};
    }
    return Curve::Adopt(std::move(*basis), std::move(controls));
}
}

/**
 * @brief Averages the specified windows for the one-end and two-end knot vectors.
 * @param parameters Finite sample coordinates in traversal order.
 * @param degree Degree of the target basis.
 * @param ends Ends requiring derivative equations.
 * @return Native clamped space if the knot sequence is valid.
 */
std::optional<Basis>
EndInterpolationBasis(std::span<const double> parameters, unsigned degree, CurveEnds ends) {
    const auto extra = ends == CurveEnds::BOTH ? 2u : 1u;
    if (degree < 2 || degree > 16 || ends < CurveEnds::START || ends > CurveEnds::BOTH ||
        parameters.size() > (1u << 18) - degree - extra - 1 ||
        parameters.size() + extra <= degree || !Ordered(parameters)) {
        return {};
    }
    const auto          count = parameters.size() + extra;
    std::vector<double> knots;
    knots.reserve(count + degree + 1);
    knots.insert(knots.end(), degree + 1, parameters.front());
    for (std::size_t i = degree + 1; i < count; ++i) {
        const auto begin = i - degree - (ends != CurveEnds::END);
        double     sum   = 0.;
        for (unsigned j = 0; j < degree; ++j) {
            sum += parameters[begin + j];
        }
        knots.push_back(sum / degree);
    }
    knots.insert(knots.end(), degree + 1, parameters.back());
    return Basis::Adopt(degree, std::move(knots));
}

/**
 * @brief Fits the native two-end derivatives system.
 * @param points Ordered spatial samples.
 * @param start Initial vector or zero for estimation.
 * @param end Final vector or zero for estimation.
 * @param degree Requested polynomial degree.
 * @param method Spacing rule.
 * @return Interpolating curve or no value.
 */
std::optional<Curve> InterpolateWithDerivatives(
    std::span<const glm::dvec3> points,
    const glm::dvec3&           start,
    const glm::dvec3&           end,
    unsigned                    degree,
    Parameterization            method) {
    return AutomaticEnds(points, start, end, degree, method, false);
}

/**
 * @brief Fits the native two-end tangents system.
 * @param points Ordered spatial samples.
 * @param start Initial vector or zero for estimation.
 * @param end Final vector or zero for estimation.
 * @param degree Requested polynomial degree.
 * @param method Spacing rule.
 * @return Interpolating curve or no value.
 */
std::optional<Curve> InterpolateWithTangents(
    std::span<const glm::dvec3> points,
    const glm::dvec3&           start,
    const glm::dvec3&           end,
    unsigned                    degree,
    Parameterization            method) {
    return AutomaticEnds(points, start, end, degree, method, true);
}

/**
 * @brief Interpolates Cartesian samples with both derivative rows.
 * @param points Samples in parameter order.
 * @param axis Prescribed domain and basis.
 * @param start First derivative at the start.
 * @param end First derivative at the end.
 * @return Interpolating curve or no value.
 */
std::optional<Curve> InterpolateWithDerivativesAt(
    std::span<const glm::dvec3> points,
    InterpolationAxis           axis,
    const glm::dvec3&           start,
    const glm::dvec3&           end) {
    return PrescribedEnds(points, axis, &start, &end);
}

/**
 * @brief Interpolates Cartesian samples with a single derivative row.
 * @param points Samples in parameter order.
 * @param axis Prescribed domain and basis.
 * @param side Constrained end.
 * @param derivative Native first derivative.
 * @return Interpolating curve or no value.
 */
std::optional<Curve> InterpolateWithDerivativeAt(
    std::span<const glm::dvec3> points,
    InterpolationAxis           axis,
    CurveEnds                   side,
    const glm::dvec3&           derivative) {
    return PrescribedEnds(
        points,
        axis,
        side == CurveEnds::START ? &derivative : nullptr,
        side == CurveEnds::END ? &derivative : nullptr);
}

/**
 * @brief Interpolates homogeneous samples with both derivative rows.
 * @param points Samples in parameter order.
 * @param axis Prescribed domain and basis.
 * @param start First derivative at the start.
 * @param end First derivative at the end.
 * @return Interpolating curve or no value.
 */
std::optional<Curve> InterpolateWithDerivativesAt(
    std::span<const glm::dvec4> points,
    InterpolationAxis           axis,
    const glm::dvec4&           start,
    const glm::dvec4&           end) {
    return PrescribedEnds(points, axis, &start, &end);
}

/**
 * @brief Interpolates homogeneous samples with a single derivative row.
 * @param points Samples in parameter order.
 * @param axis Prescribed domain and basis.
 * @param side Constrained end.
 * @param derivative Native first derivative.
 * @return Interpolating curve or no value.
 */
std::optional<Curve> InterpolateWithDerivativeAt(
    std::span<const glm::dvec4> points,
    InterpolationAxis           axis,
    CurveEnds                   side,
    const glm::dvec4&           derivative) {
    return PrescribedEnds(
        points,
        axis,
        side == CurveEnds::START ? &derivative : nullptr,
        side == CurveEnds::END ? &derivative : nullptr);
}

}
