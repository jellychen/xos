/**
 * @file drop-iso.cc
 * @brief Tests a projected line before subdividing a spatial curve.
 * @details Adapted from SmSurface::DropIsoCurve, SmVector3d::AngleBetween and SmEdgeuse.
 * See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "drop-iso.h"

#include "drop-frame.h"
#include "drop-origin.h"
#include "face-quadrature.h"
#include "solid/curve/curve-values.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point            = glm::dvec3;
using UV               = glm::dvec2;
constexpr double kZero = 1.e-12;

/**
 * @brief Computes the tangent angle using the cross product near parallel directions.
 * @param axis Surface derivative.
 * @param projected Spatial tangent in the tangent plane.
 * @return Unsigned angle, or a right angle for an unusable direction.
 */
double Angle(Point axis, Point projected) noexcept {
    const double a = glm::dot(axis, axis), b = glm::dot(projected, projected);
    if (a <= 1.e-24 || b <= 1.e-24) {
        return std::numbers::pi / 2.;
    }
    const auto d      = glm::dot(axis, projected);
    const auto square = d * d / a / b;
    if (square < .81) {
        return std::acos((d < 0. ? -1. : 1.) * std::sqrt(square));
    }
    const auto cross = glm::cross(axis, projected);
    const auto angle = std::asin(std::sqrt(glm::dot(cross, cross) / a / b));
    return d < 0. ? std::numbers::pi - angle : angle;
}

/**
 * @brief Counts distinct knots retained by the clipped sampling interval.
 * @param basis Spatial basis.
 * @param range Active parameters.
 * @return Number of equal steps including the final endpoint.
 */
std::size_t Steps(const Basis& basis, UV range) noexcept {
    double      previous = 0., first = 0., last = 0.;
    bool        seen  = false;
    std::size_t count = 0;
    for (double t : basis.Knots()) {
        if (seen && std::abs(t - previous) <= kZero) {
            continue;
        }
        previous = t;
        seen     = true;
        if (t < range.x - 1.e-6 || t > range.y + 1.e-6) {
            continue;
        }
        if (!count) {
            first = t;
        }
        last = t;
        ++count;
    }
    if (!count || !SameAbscissa(first, range.x)) {
        ++count;
    }
    if (count == 1 || !SameAbscissa(last, range.y)) {
        ++count;
    }
    return count;
}

/**
 * @brief Tries four combinations of one-sided partials in native order.
 * @param patch Borrowed evaluator.
 * @param start Projected start.
 * @param tangent Outgoing spatial tangent.
 * @return Signed unit axis, parameter scale and squared derivative lengths.
 */
std::optional<std::pair<UV, Point>>
Direction(TensorEvaluator& patch, UV start, Point tangent) noexcept {
    constexpr double limit = std::numbers::pi / 180.;
    for (auto side :
         {glm::bvec2(false, false),
          glm::bvec2(false, true),
          glm::bvec2(true, true),
          glm::bvec2(true, false)}) {
        const auto jet = patch.NonzeroTangents(start, side);
        if (!jet) {
            return {};
        }
        auto       normal = glm::cross(jet->du_, jet->dv_);
        const auto length = glm::length(normal);
        if (length > kZero) {
            normal /= length;
        } else {
            const auto n = DropFrame::RegularNormal(*jet);
            if (!n) {
                return {};
            }
            normal = *n;
        }
        const auto projected = tangent - normal * glm::dot(tangent, normal);
        for (int axis = 0; axis < 2; ++axis) {
            const auto angle    = Angle(axis ? jet->dv_ : jet->du_, projected);
            const bool negative = angle > std::numbers::pi - limit;
            if (!negative && !(angle < limit)) {
                continue;
            }
            const auto basis = patch.NonzeroTangents(start, glm::bvec2(negative));
            if (!basis) {
                return {};
            }
            const auto scale = glm::length(axis ? basis->dv_ : basis->du_) / glm::length(tangent);
            UV         step(0.);
            step[axis] = negative ? -1. : 1.;
            return std::pair{
                step,
                Point(scale, glm::dot(basis->du_, basis->du_), glm::dot(basis->dv_, basis->dv_))};
        }
    }
    return {};
}

}

/**
 * @brief Compares evenly spaced spatial samples with surface normal lines.
 * @param patch Polynomial chart.
 * @param edge Original spline.
 * @param interval Requested curve interval.
 * @param start UV start point.
 * @param low Minimum parameters.
 * @param high Maximum parameters.
 * @param approximation Allowed normal-line error.
 * @return Measured UV line or no value for a miss or invalid input.
 */
std::optional<DropIso> DropIso::Find(
    TensorEvaluator& patch,
    const Curve&     edge,
    UV               interval,
    UV               start,
    UV               low,
    UV               high,
    double           approximation) {
    const auto range = edge.Space().Range();
    if (!patch.Polynomial() ||
        !(range.x <= interval.x && interval.x < interval.y && interval.y <= range.y) ||
        !(std::isfinite(approximation) && approximation > 0.)) {
        return {};
    }
    for (int axis = 0; axis < 2; ++axis) {
        const auto domain = patch.Net().basis_[axis].Range();
        if (!(domain.x <= low[axis] && low[axis] <= start[axis] && start[axis] <= high[axis] &&
              low[axis] < high[axis] && high[axis] <= domain.y)) {
            return {};
        }
    }
    const auto&  basis    = edge.Space();
    const auto   controls = edge.Controls();
    const auto   weighted = std::ranges::any_of(controls, [](const auto& p) { return p.w != 1.; });
    const double width    = interval.y - interval.x;
    Point        tangent(0.);
    for (double fraction : {0., 1.e-6, 1.e-3}) {
        const auto                            t    = interval.x + fraction * width;
        const auto                            span = basis.Span(t);
        std::array<std::array<double, 17>, 3> rows;
        if (!FillShortRows<true, false>(basis, span, t, rows)) {
            return {};
        }
        const auto jet = ReduceCurve<1, Point>(
            rows, controls.data() + span - basis.Degree(), basis.Degree(), weighted);
        if (!jet) {
            return {};
        }
        tangent = (*jet)[1];
        if (glm::dot(tangent, tangent) >= 1.e-24) {
            break;
        }
    }
    const auto direction = Direction(patch, start, tangent);
    if (!direction) {
        return {};
    }
    const auto& [axis, metrics] = *direction;
    if (!(metrics.x > 0. && std::isfinite(metrics.x))) {
        return {};
    }
    const auto count    = Steps(basis, interval);
    double     distance = 0., deviation = 0.;
    UV         uv = start;
    for (std::size_t i = 1; i <= count; ++i) {
        const auto step   = i < count ? (double(i) / double(count)) * width : width;
        uv                = glm::clamp(start + axis * step / metrics.x, low, high);
        const auto t      = std::clamp(interval.x + step, interval.x, interval.y);
        const auto target = CurvePoint<Point>(basis, controls, t, false, weighted);
        Point      point;
        const auto jet = patch.NonzeroTangents(uv);
        if (!target || !jet || !patch.Position(uv, point)) {
            return {};
        }
        const auto normal = DropFrame::RegularNormal(*jet);
        if (!normal) {
            return {};
        }
        const auto offset = glm::dot(*target - point, *normal) / glm::dot(*normal, *normal);
        const auto error  = glm::distance(*target, point + *normal * offset);
        if (!(error <= approximation)) {
            return {};
        }
        distance  = std::max(distance, std::abs(offset));
        deviation = std::max(deviation, error);
    }
    if (glm::distance(uv, start) < 1.e-6 && (metrics.y <= kZero || metrics.z <= kZero)) {
        return {};
    }
    auto space = Basis::Adopt(1, {interval.x, interval.x, interval.y, interval.y});
    if (!space) {
        return {};
    }
    auto line =
        Curve::Adopt(std::move(*space), {glm::dvec4(start, 0., 1.), glm::dvec4(uv, 0., 1.)});
    if (!line) {
        return {};
    }
    return DropIso{std::move(*line), distance, deviation};
}

namespace {
/**
 * @brief Tests one natural seam at six native stations on a regular band.
 * @param patch Polynomial surface.
 * @param low Lower natural limits.
 * @param high Upper natural limits.
 * @param fixed Constant coordinate.
 * @param approximation Explicit projection tolerance, absent during global point solving.
 * @return Whether the two sides agree without collapsing the section.
 */
bool Closed(
    TensorEvaluator&      patch,
    UV                    low,
    UV                    high,
    int                   fixed,
    std::optional<double> approximation) {
    for (unsigned i = 1; i <= 6; ++i) {
        UV a = low + (double(i) / 7.) * (high - low), b = a, mid = a;
        a[fixed]   = low[fixed];
        b[fixed]   = high[fixed];
        mid[fixed] = (a[fixed] + b[fixed]) / 2.;
        Point left, right, center;
        if (!patch.Position(a, left) || !patch.Position(b, right)) {
            return {};
        }
        const auto   extent = glm::abs(right);
        const double tolerance =
            approximation.value_or(kZero * 1000. * (1. + std::max({extent.x, extent.y, extent.z})));
        if (!(glm::dot(left - right, left - right) <= tolerance * tolerance) ||
            !patch.Position(mid, center)) {
            return false;
        }
        const auto d = center - left, e = center - right;
        // Tiny circular sections need a separate curvature test before they can be accepted.
        if (!(std::max(glm::dot(d, d), glm::dot(e, e)) >= 4. * tolerance * tolerance)) {
            return {};
        }
    }
    return true;
}

/**
 * @brief Returns the first sorted minimum for a regular, singly closed band.
 * @details SmSurfPtGlobalSolver::CheckSeams uses the default spatial closure
 * threshold, independently of the tolerance used to find the two UV lines.
 * @param patch Natural support.
 * @param target Spatial point at the seam test parameter.
 * @param low Lower natural limits.
 * @param high Upper natural limits.
 * @param fixed Constant coordinate.
 * @param tolerance Spatial solve tolerance.
 * @return Normal evaluation point or no value on an unresolved branch.
 */
std::optional<UV>
SeamPoint(TensorEvaluator& patch, Point target, UV low, UV high, int fixed, double tolerance) {
    const bool closed = Closed(patch, low, high, fixed, {});
    const auto search = DropOrigin::Find(
        patch, target, low, high, tolerance, closed ? std::optional(fixed) : std::nullopt);
    if (!search) {
        return {};
    }
    auto uv = search->minimum_.uv_;
    if (closed) {
        const bool lower  = uv[fixed] < (low[fixed] + high[fixed]) / 2.;
        const auto near   = lower ? low[fixed] : high[fixed];
        const auto extent = glm::abs(target);
        const auto tight  = kZero * (1. + std::max({extent.x, extent.y, extent.z}));
        if (std::abs(uv[fixed] - near) > .001 * glm::length(high - low)) {
            return {};
        }
        auto test = uv;
        if (std::abs(uv[fixed] - near) > tight) {
            test[fixed]     = near;
            const auto side = patch.NonzeroTangents(test);
            if (!side) {
                return {};
            }
            if (glm::distance(side->point_, target) <= search->minimum_.distance_) {
                uv = test;
            }
        }
        test[fixed]      = lower ? high[fixed] : low[fixed];
        const auto other = patch.NonzeroTangents(test);
        if (!other) {
            return {};
        }
        if (glm::distance(other->point_, target) < search->minimum_.distance_ + 1.e-6 && !lower) {
            uv = test;
        }
    }
    return uv;
}

}

/**
 * @brief Checks six interior samples as in SmSurface::IsClosed, without welding the two sides.
 * @param patch Surface with the original natural domain.
 * @param edge Spatial curve for a second independent projection.
 * @param line First linear trim on a natural side.
 * @param approximation Spatial tolerance.
 * @return Second linear trim or no value for open, short or unresolved support.
 */
std::optional<DropIso> DropIso::Opposite(
    TensorEvaluator& patch,
    const Curve&     edge,
    const Curve&     line,
    double           approximation) {
    const auto controls = line.Controls();
    if (controls.size() != 2 || controls[0].w != 1. || controls[1].w != 1. ||
        !(approximation > 0. && std::isfinite(approximation))) {
        return {};
    }
    UV         start(controls.front()), end(controls.back());
    const int  fixed = start.x == end.x ? 0 : 1;
    const auto u = patch.Net().basis_[0].Range(), v = patch.Net().basis_[1].Range();
    const UV   low(u.x, v.x), high(u.y, v.y);
    if (start == end || start[fixed] != end[fixed] ||
        (start[fixed] != low[fixed] && start[fixed] != high[fixed])) {
        return {};
    }
    if (!Closed(patch, low, high, fixed, approximation)) {
        return {};
    }
    start[fixed] = start[fixed] == low[fixed] ? high[fixed] : low[fixed];
    auto other   = Find(patch, edge, line.Space().Range(), start, low, high, approximation);
    if (!other || other->line_.Controls().back()[fixed] != start[fixed]) {
        return {};
    }
    return other;
}

std::optional<DropIso::Seam> DropIso::SelectSeam(
    TensorEvaluator& patch,
    const Curve&     edge,
    const Curve&     first,
    const Curve&     second,
    bool             reversed,
    double           tolerance) {
    const auto u = patch.Net().basis_[0].Range(), v = patch.Net().basis_[1].Range();
    const UV   low{u.x, v.x}, high{u.y, v.y};
    const auto range = first.Space().Range();
    if (!patch.Polynomial() ||
        std::ranges::any_of(edge.Controls(), [](const auto& p) { return p.w != 1.; }) ||
        range != second.Space().Range() || first.Controls().size() != 2 ||
        second.Controls().size() != 2 || range.x < edge.Space().Range().x ||
        range.y > edge.Space().Range().y) {
        return {};
    }
    const auto t   = range.x + .48765 * (range.y - range.x);
    const auto jet = CurveDerivatives<Point>(edge.Space(), edge.Controls(), t, 1, true, false);
    const auto a   = CurvePoint<Point>(first.Space(), first.Controls(), t, false, false);
    const auto b   = CurvePoint<Point>(second.Space(), second.Controls(), t, false, false);
    if (!jet || !a || !b) {
        return {};
    }
    const auto target = (*jet)[0], tangent = reversed ? -(*jet)[1] : (*jet)[1];
    const int  fixed = first.Controls()[0].x == first.Controls()[1].x ? 0 : 1;
    if (first.Controls()[0][fixed] != first.Controls()[1][fixed] ||
        second.Controls()[0][fixed] != second.Controls()[1][fixed] ||
        !((first.Controls()[0][fixed] == low[fixed] &&
           second.Controls()[0][fixed] == high[fixed]) ||
          (first.Controls()[0][fixed] == high[fixed] &&
           second.Controls()[0][fixed] == low[fixed]))) {
        return {};
    }
    const auto point = SeamPoint(patch, target, low, high, fixed, tolerance);
    if (!point) {
        return {};
    }
    const auto uv        = *point;
    const auto normalJet = patch.NonzeroTangents(uv, glm::bvec2(true));
    const auto j1        = patch.NonzeroTangents(glm::clamp(UV(*a), low, high), glm::bvec2(true));
    const auto j2        = patch.NonzeroTangents(glm::clamp(UV(*b), low, high), glm::bvec2(true));
    if (!normalJet || !j1 || !j2) {
        return {};
    }
    const auto normal = DropFrame::RegularNormal(*normalJet);
    if (!normal) {
        return {};
    }
    const auto cross = glm::cross(*normal, tangent);
    if (!(glm::dot(cross, cross) > 1.e-24)) {
        return {};
    }
    const auto       binormal = cross / glm::length(cross);
    constexpr double pi       = std::numbers::pi;
    auto             parallel = [&](Point axis) {
        const double angle = Angle(axis, tangent);
        return (angle > pi / 2. ? pi - angle : angle) < 2. * pi / 180.;
    };
    auto preferSecond = [&](Point da, Point db, double x, double y) {
        const auto alpha = Angle(da, binormal), beta = Angle(db, binormal);
        const auto opposite = pi - std::max(alpha, beta), same = std::min(alpha, beta);
        const bool firstWins = (opposite < same && x > y) || (opposite > same && x < y);
        return Seam{
            !firstWins, uv, {alpha, beta}
        };
    };
    if (parallel(j1->dv_) || parallel(j2->dv_)) {
        return preferSecond(j1->du_, j2->du_, a->x, b->x);
    }
    if (parallel(j1->du_) || parallel(j2->du_)) {
        return preferSecond(j1->dv_, j2->dv_, a->y, b->y);
    }
    return {};
}

}
