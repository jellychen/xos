/**
 * @file uv-spline.cc
 * @brief Evaluates native pcurve records using only the active control span.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "uv-spline.h"

#include "curve-values.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
/**
 * @brief Infers the spline degree without unsigned subtraction on truncated records.
 * @param knots Full knot sequence.
 * @param count Number of poles.
 * @return Validated local basis or no value.
 */
std::optional<Basis> SpaceFor(std::span<const double> knots, std::size_t count) {
    if (count >= knots.size() || knots.size() - count > UVSpline::MaxDegree() + 1) {
        return {};
    }
    return Basis::Create(unsigned(knots.size() - count - 1), knots);
}
}

/**
 * @brief Transfers the validated curve without copying controls.
 * @param basis Original parameter space.
 * @param controls Finite control vertices with positive weights.
 * @param rational Whether to evaluate rational basis derivatives.
 */
UVSpline::UVSpline(Basis&& basis, std::vector<glm::dvec3>&& controls, bool rational) noexcept
    : basis_(std::move(basis)), controls_(std::move(controls)), rational_(rational) {
}

/**
 * @brief Promotes finite two-dimensional poles with unit weights.
 * @param knots Full knot sequence.
 * @param points Cartesian parameter pairs.
 * @return Complete polynomial spline or no value.
 */
std::optional<UVSpline> UVSpline::Create(
    std::span<const double>     knots,
    std::span<const glm::dvec2> points) {
    auto basis = SpaceFor(knots, points.size());
    if (!basis) {
        return {};
    }
    std::vector<glm::dvec3> controls;
    controls.reserve(points.size());
    for (const auto uv : points) {
        if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
            return {};
        }
        controls.emplace_back(uv, 1.);
    }
    return UVSpline(std::move(*basis), std::move(controls), false);
}

/**
 * @brief Enforces the minimum rational weight of a parameter curve record.
 * @param knots Full knot sequence.
 * @param homogeneous Weighted UV poles.
 * @return Complete rational spline or no value.
 */
std::optional<UVSpline> UVSpline::Rational(
    std::span<const double>     knots,
    std::span<const glm::dvec3> homogeneous) {
    auto basis = SpaceFor(knots, homogeneous.size());
    if (!basis || std::ranges::any_of(homogeneous, [](const auto& p) {
            return !Detail::Finite(p) || p.z < 1e-12;
        })) {
        return {};
    }
    return UVSpline(std::move(*basis), {homogeneous.begin(), homogeneous.end()}, true);
}

/**
 * @brief Evaluates polynomial or weighted derivatives in control index order.
 * @param t Spatial parameter, allowing rounding at the two stops.
 * @param order Highest requested derivative from zero through four.
 * @param left Choose the span on the left.
 * @return Finite point and requested derivative.
 */
std::optional<std::array<glm::dvec2, 5>> UVSpline::Derivatives(double t, unsigned order, bool left)
    const noexcept {
    const auto range = basis_.Range();
    const auto slack = 8. * std::numeric_limits<double>::epsilon() *
                       std::max({1., std::abs(range.x), std::abs(range.y)});
    if (!(t >= range.x - slack && t <= range.y + slack)) {
        return {};
    }
    if (analytic_line_) {
        if (order > 4) {
            return {};
        }
        const auto   a     = glm::dvec2(controls_[0]);
        const auto   run   = glm::dvec2(controls_[1]) - a;
        const double scale = glm::length(run);
        const double width = range.y - range.x;
        if (!(scale > 0. && width > 0.)) {
            return {};
        }
        const auto                unit = run / scale;
        std::array<glm::dvec2, 5> values{};
        values[0] = a + ((t - range.x) / width) * unit * scale;
        if (order > 0) {
            values[1] = unit * scale * (1. / width);
        }
        return values;
    }
    return Detail::CurveDerivatives<glm::dvec2>(basis_, controls_, t, order, left, rational_);
}

/**
 * @brief Evaluates a single point.
 * @param t Edge parameter.
 * @param left Select the preceding span at a knot.
 * @return Unwrapped UV position or no value.
 */
std::optional<glm::dvec2> UVSpline::Point(double t, bool left) const noexcept {
    if (const auto jet = Derivatives(t, 0, left)) {
        return (*jet)[0];
    }
    return {};
}

/**
 * @brief Evaluates one position and its tangent.
 * @param t Edge parameter.
 * @param left Select left derivative at a break.
 * @return Position and tangent if both are finite.
 */
std::optional<std::array<glm::dvec2, 2>> UVSpline::Jet(double t, bool left) const noexcept {
    if (const auto rows = Derivatives(t, 1, left)) {
        return std::array{(*rows)[0], (*rows)[1]};
    }
    return {};
}
}
