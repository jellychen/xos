/**
 * @file joints.cc
 * @brief Edits spline continuity and degree using inverse knot insertion.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "joints.h"

#include "span-gap.h"

#include "solid/nurbs/bezier-span.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/nurbs/knot-removal.h"
#include "solid/nurbs/degree-span.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Pole  = glm::dvec4;
using Point = glm::dvec3;
using Net   = std::array<Pole, 18>;

/**
 * @brief Measures a residual with safe scaling for very small and very large components.
 * @param v Spatial residual.
 * @return Euclidean length.
 */
double Norm(Point v) noexcept {
    return std::hypot(v.x, v.y, v.z);
}

/**
 * @brief Bounds displacement by reinserting the omitted knot in the affected basis.
 * @param knots Current knots before removal.
 * @param poles Current controls covering the affected support.
 * @param d Polynomial degree.
 * @param first First affected control.
 * @param last Last affected control.
 * @param t Knot to restore.
 * @param trial Proposed controls from first minus one through last.
 * @return Maximum Cartesian movement including insertion roundoff.
 */
double Movement(
    std::span<const double> knots,
    std::span<const Pole>   poles,
    unsigned                d,
    std::size_t             first,
    std::size_t             last,
    double                  t,
    const Net&              trial) noexcept {
    constexpr auto kFailure = std::numeric_limits<double>::infinity();
    const auto     origin   = Point(poles[first]) / poles[first].w;
    if (!Detail::Finite(origin)) {
        return kFailure;
    }
    double     reach = 0., scale = 0., minWeight = kFailure, maxWeight = 0.;
    bool       rational = false;
    const auto left     = first > d ? first - d : 0;
    for (auto j = left; j <= std::min(last + d, poles.size() - 1); ++j) {
        const auto h    = poles[j];
        const auto p    = Point(h) / h.w;
        const auto norm = Norm(p - origin);
        if (!std::isfinite(norm)) {
            return kFailure;
        }
        reach     = std::max(reach, norm);
        minWeight = std::min(minWeight, h.w);
        maxWeight = std::max(maxWeight, h.w);
        rational |= h.w != 1.;
    }
    for (std::size_t i = 0; i <= last - first + 1; ++i) {
        const auto h = trial[i];
        rational |= h.w != 1.;
        minWeight = std::min(minWeight, h.w);
        maxWeight = std::max(maxWeight, h.w);
    }
    /*
     * For the changed basis functions, Q - P = (Xq-Xp - P*(Wq-Wp))/Wq.
     * Inserting the knot restores a common nonnegative partition of unity.
     */
    double                gap = 0., weightGap = 0.;
    std::array<Point, 17> differences;
    for (auto i = first; i <= last; ++i) {
        const auto f = (t - knots[i]) / (knots[i + d + 1] - knots[i]);
        if (!(f > 0. && f < 1.)) {
            return kFailure;
        }
        const auto l = trial[i - first], r = trial[i - first + 1], p = poles[i];
        const auto a = Point(l) - l.w * origin, b = Point(r) - r.w * origin,
                   c        = Point(p) - p.w * origin;
        const auto residual = (1. - f) * a + f * b - c;
        const auto length   = Norm(residual);
        if (!std::isfinite(length)) {
            return kFailure;
        }
        differences[i - first] = residual;
        gap                    = std::max(gap, length);
        weightGap              = std::max(weightGap, std::abs((1. - f) * l.w + f * r.w - p.w));
        scale                  = std::max({scale, Norm(a), Norm(b), Norm(c)});
    }
    if (!rational && gap > 0. && first != last) {
        /*
         * A difference spline vanishes outside the union of the affected basis supports.
         * Its local Bernstein hull is tighter than the unrefined control hull.
         */
        double refined = 0.;
        for (auto span = std::max<std::size_t>(d, first);
             span <= std::min(last + d, poles.size() - 1);
             ++span) {
            if (knots[span] == knots[span + 1]) {
                continue;
            }
            std::array<Point, 17> net;
            for (unsigned j = 0; j <= d; ++j) {
                const auto index = span - d + j;
                net[j] = index >= first && index <= last ? differences[index - first] : Point(0.);
            }
            if (!Detail::BezierSpan(knots, d, span, knots[span], knots[span + 1], net)) {
                return kFailure;
            }
            for (unsigned j = 0; j <= d; ++j) {
                refined = std::max(refined, Norm(net[j]));
            }
        }
        gap = std::min(gap, refined + gap * Detail::Gamma(24 * d));
    }
    if (rational) {
        scale += Norm(origin) * maxWeight;
        weightGap += Detail::Gamma(12) * maxWeight;
    }
    const auto noise = Detail::Gamma(32) * scale + 128. * std::numeric_limits<double>::denorm_min();
    const auto bound = (gap + noise + (reach + noise / minWeight) * weightGap) / minWeight;
    return bound * (1. + Detail::Gamma(12));
}

/**
 * @brief Inverts one knot insertion from both ends and commits only an accepted candidate.
 * @param knots Working knot prefix including right support.
 * @param poles Working polygon including right support.
 * @param d Polynomial degree.
 * @param r Last copy of the knot.
 * @param copies Current multiplicity.
 * @param polynomial Whether the original weights are implicit.
 * @param budget Remaining displacement allowance.
 * @return Accepted displacement or no value when the knot must stay.
 */
std::optional<double> Omit(
    std::vector<double>& knots,
    std::vector<Pole>&   poles,
    unsigned             d,
    std::size_t          r,
    unsigned             copies,
    bool                 polynomial,
    double               budget) {
    const auto   first = r - d, last = r - copies;
    const double t = knots[r];
    Net          trial;
    if (!Detail::InvertKnot(knots, poles, d, r, copies, polynomial, trial)) {
        return {};
    }
    const auto bound = Movement(knots, poles, d, first, last, t, trial);
    if (!(bound <= budget)) {
        return {};
    }
    std::copy_n(trial.begin() + 1, last - first, poles.begin() + first);
    poles.erase(poles.begin() + last);
    knots.erase(knots.begin() + r);
    return bound;
}

/**
 * @brief Streams full joints through a short lookahead window so erases never shift the entire
 * tail.
 * @param curve Original clamped curve.
 * @param polynomial Whether all input weights equal one.
 * @param tolerance Per-parameter motion budget.
 * @return Reduced curve and accumulated upper bound, or no value on invalid data.
 */
std::optional<CurveChange> Thin(const Curve& curve, bool polynomial, double tolerance) {
    const auto&         space = curve.Space();
    const auto          d     = space.Degree();
    const auto          k     = space.Knots();
    const auto          p     = curve.Controls();
    std::vector<double> knots;
    std::vector<Pole>   poles;
    knots.reserve(k.size());
    poles.reserve(p.size());
    std::size_t copied = 0, removed = 0;
    double      maximum = 0., spent = 0.;
    for (std::size_t end = d + 1; end < p.size();) {
        const auto start = end;
        while (end < p.size() && k[start] == k[end]) {
            ++end;
        }
        if (end - start != d) {
            continue;
        }
        const auto target = std::min(end + d, p.size());
        poles.insert(poles.end(), p.begin() + copied, p.begin() + target);
        const auto count = copied ? copied + d + 1 : 0;
        knots.insert(knots.end(), k.begin() + count, k.begin() + target + d + 1);
        copied        = target;
        unsigned done = 0;
        for (; done < d; ++done) {
            const auto bound =
                Omit(knots, poles, d, end - 1 - removed, d - done, polynomial, tolerance - spent);
            if (!bound) {
                break;
            }
            ++removed;
            spent += *bound;
        }
        maximum = std::max(maximum, spent);
        /*
         * A full knot bounds all later removals on its right.
         */
        if (!done) {
            spent = 0.;
        }
    }
    if (!removed) {
        return CurveChange{curve, 0.};
    }
    poles.insert(poles.end(), p.begin() + copied, p.end());
    knots.insert(knots.end(), k.begin() + copied + d + 1, k.end());
    auto basis = Basis::Adopt(d, std::move(knots));
    if (!basis) {
        return {};
    }
    auto out = Curve::Adopt(std::move(*basis), std::move(poles));
    if (!out) {
        return {};
    }
    return CurveChange{std::move(*out), maximum};
}

}

/**
 * @brief Removes redundant knot copies while bounding motion of the positive-weight curve.
 * @param curve Clamped spatial spline.
 * @param tolerance Finite nonnegative distance budget.
 * @return Edited curve and motion bound, or no value for invalid input.
 */
std::optional<CurveChange> WithoutSmoothJoints(const Curve& curve, double tolerance) {
    bool polynomial;
    if (!Detail::DegreeSpanCount(curve.Space()) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial) ||
        !(tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    return Thin(curve, polynomial, tolerance);
}

/**
 * @brief Reduces a clamped planar polynomial spline by one degree without a distance limit.
 * @param spline Planar spline of degree at least two.
 * @return Reduced spline or no value for unsupported input.
 */
std::optional<UVSpline> DegreeReduced(const UVSpline& spline) {
    if (spline.Space().Degree() < 2) {
        return {};
    }
    std::vector<Pole> poles;
    poles.reserve(spline.Controls().size());
    for (auto h : spline.Controls()) {
        if (h.z != 1.) {
            return {};
        }
        poles.emplace_back(h.x, h.y, 0., 1.);
    }
    const auto source = Curve::Adopt(Basis(spline.Space()), std::move(poles));
    if (!source) {
        return {};
    }
    const auto result = ReduceDegreeOnce(*source, std::numeric_limits<double>::max());
    if (!result) {
        return {};
    }
    std::vector<glm::dvec2> uv;
    uv.reserve(result->Controls().size());
    for (auto p : result->Controls()) {
        uv.emplace_back(p);
    }
    return UVSpline::Create(result->Space().Knots(), uv);
}

}
