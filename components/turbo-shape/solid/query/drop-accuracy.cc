/**
 * @file drop-accuracy.cc
 * @brief Measures deviation from the surface normal at projected Hermite samples.
 * @details Adapted from SmDropPt::TestSpanAccuracy and smsurf_IsPointOnNormal. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-accuracy.h"

#include "solid/affine/orthogonal.h"
#include "solid/curve/curve-values.h"
#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using UV    = glm::dvec2;
using Point = glm::dvec3;
using Rows  = std::array<std::array<double, 17>, 3>;

/**
 * @brief Evaluates the active spatial span without a denominator on unit weights.
 * @param edge Original spline.
 * @param t Native parameter inside the interval.
 * @return Position and tangent, absent if the basis cannot be evaluated.
 */
std::optional<std::array<Point, 5>> EdgeJet(const Curve& edge, double t) noexcept {
    const auto& basis = edge.Space();
    const auto  k     = basis.Span(t);
    Rows        rows;
    if (!FillShortRows<true, false>(basis, k, t, rows)) {
        return {};
    }
    const auto poles    = edge.Controls().subspan(k - basis.Degree(), basis.Degree() + 1);
    const bool weighted = std::ranges::any_of(poles, [](const auto& p) { return p.w != 1.; });
    return ReduceCurve<1, Point>(rows, poles.data(), basis.Degree(), weighted);
}

/**
 * @brief Preserves the polynomial evaluation order at a sided surface point.
 * @param support Tensor chart being tested.
 * @param uv Clamped point.
 * @param i Active U span selected for the limiting direction.
 * @param j Active V span selected for the limiting direction.
 * @return First partials and position or no value on an invalid span.
 */
std::optional<SurfaceJet>
ChartJet(const Surface& support, UV uv, std::size_t i, std::size_t j) noexcept {
    const auto& net    = *support.ControlNet();
    const auto& [u, v] = net.basis_;
    Rows a, b;
    if (!FillShortRows<false, false>(u, i, uv.x, a) ||
        !FillShortRows<false, false>(v, j, uv.y, b)) {
        return {};
    }
    SurfaceJet result;
    for (unsigned x = 0; x <= u.Degree(); ++x) {
        for (unsigned y = 0; y <= v.Degree(); ++y) {
            const auto& pole = net.controls_[(j - v.Degree() + y) * u.Count() + i - u.Degree() + x];
            if (pole.w != 1.) {
                if (i != u.Span(uv.x) || j != v.Span(uv.y)) {
                    return {};
                }
                return support.Jet(uv.x, uv.y, 1);
            }
            const Point p(pole);
            result.point_ += (a[0][x] * b[0][y]) * p;
            result.du_ += (a[1][x] * b[0][y]) * p;
            result.dv_ += (a[0][x] * b[1][y]) * p;
        }
    }
    return result;
}

}

/**
 * @brief Checks three Hermite probes against the corresponding surface normal lines.
 * @param support Regular tensor support.
 * @param edge Spatial curve.
 * @param span Projected interval.
 * @param low Minimum allowed UV.
 * @param high Maximum allowed UV.
 * @param tolerance Absolute tolerance before normal-distance scaling.
 * @return Partial statistics on a failed test or no value on an evaluation error.
 */
std::optional<DropAccuracy> DropAccuracy::Test(
    const Surface&  support,
    const Curve&    edge,
    const DropSpan& span,
    UV              low,
    UV              high,
    double          tolerance) noexcept {
    const auto& [a, b] = span;
    const auto  dt     = b.parameter_ - a.parameter_;
    const auto* net    = support.ControlNet();
    if (!net || !(std::isfinite(dt) && dt > 0. && std::isfinite(tolerance) && tolerance > 0.) ||
        a.parameter_ < edge.Space().Range().x || b.parameter_ > edge.Space().Range().y) {
        return {};
    }
    for (int j = 0; j < 2; ++j) {
        const auto range = net->basis_[j].Range();
        if (!(low[j] >= range.x && high[j] <= range.y && low[j] < high[j])) {
            return {};
        }
    }

    const auto   da = a.derivative_ * dt, db = b.derivative_ * dt;
    const auto   c = -3. * a.point_ - 2. * da + 3. * b.point_ - db;
    const auto   d = 2. * a.point_ + da - 2. * b.point_ + db;
    DropAccuracy result;
    result.parameter_ = a.parameter_;
    for (double t : {.25, .5, .75}) {
        const auto uv = a.point_ + t * (da + t * (c + t * d));
        if (!std::isfinite(uv.x) || !std::isfinite(uv.y)) {
            return {};
        }
        const auto clamped = glm::clamp(uv, low, high);
        if (uv.x + 1.e-12 < low.x || uv.y + 1.e-12 < low.y || uv.x - 1.e-12 > high.x ||
            uv.y - 1.e-12 > high.y) {
            const auto p = support.Point(uv.x, uv.y), q = support.Point(clamped.x, clamped.y);
            if (!p || !q) {
                return {};
            }
            if (glm::distance(*p, *q) > tolerance) {
                result.accepted_ = false;
                break;
            }
        }
        const auto parameter = a.parameter_ + t * dt;
        const auto sample    = EdgeJet(edge, parameter);
        const auto& [u, v]   = net->basis_;
        const auto i = u.Span(clamped.x), j = v.Span(clamped.y);
        auto       jet = ChartJet(support, clamped, i, j);
        if (!sample || !jet) {
            return {};
        }

        // Choose limiting derivatives in the projected direction at repeated knots.
        const bool leftU = glm::dot(jet->du_, (*sample)[1]) < 0.;
        const bool leftV = glm::dot(jet->dv_, (*sample)[1]) < 0.;
        const auto fromU = leftU && clamped.x == u.Knots()[i] ? u.Span(clamped.x, true) : i;
        const auto fromV = leftV && clamped.y == v.Knots()[j] ? v.Span(clamped.y, true) : j;
        if (fromU != i || fromV != j) {
            jet = ChartJet(support, clamped, fromU, fromV);
            if (!jet) {
                return {};
            }
        }
        auto normal = glm::cross(jet->du_, jet->dv_);
        if (!Unitize(normal)) {
            return {};
        }
        const auto& point    = (*sample)[0];
        const auto  distance = glm::dot(point - jet->point_, normal) / glm::dot(normal, normal);
        const auto  error    = glm::distance(jet->point_ + distance * normal, point);
        if (!std::isfinite(distance) || !std::isfinite(error)) {
            return {};
        }
        if (!(error < tolerance * std::max(1., std::abs(distance)))) {
            result.accepted_ = false;
            break;
        }
        if (std::abs(distance) > result.distance_) {
            result.distance_  = std::abs(distance);
            result.parameter_ = parameter;
        }
        result.deviation_ = std::max(result.deviation_, error);
    }
    return result;
}

}
