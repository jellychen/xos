/**
 * @file drawing-spans.cc
 * @brief Rejoins smooth polynomial knots and partitions planar control nets.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "projection-net.h"

#include "joints.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {

/**
 * @brief Measures the outward rounded knot tolerance from control extent.
 * @param poles Unit-weight planar controls.
 * @return Absolute tolerance in sketch units.
 */
double JointTolerance(std::span<const glm::dvec4> poles) noexcept {
    glm::dvec2 low(poles.front()), high = low;
    for (auto h : poles) {
        low  = glm::min(low, glm::dvec2(h));
        high = glm::max(high, glm::dvec2(h));
    }
    const auto up = [](double v) {
        return std::nextafter(v, std::numeric_limits<double>::infinity());
    };
    return up(1.e-12 * up(1. + up(std::max(high.x - low.x, high.y - low.y))));
}

/**
 * @brief Attempts exact-position joint removals in increasing knot order.
 * @param spline Polynomial planar source.
 * @param poles Lifted source controls.
 * @return Reduced curve or no value to keep the original record.
 */
std::optional<Curve> Merge(const ProjectedSpline& spline, std::span<const glm::dvec4> poles) {
    const auto& k     = spline.knots_;
    auto        basis = Basis::Create(spline.degree_, k);
    if (!basis) {
        return {};
    }
    auto active = Curve::Create(*basis, poles);
    if (!active) {
        return {};
    }

    double tolerance = JointTolerance(poles);
    for (std::size_t i = spline.degree_ + 1; i < poles.size();) {
        const auto first = i;
        while (i < poles.size() && k[i] == k[first]) {
            ++i;
        }
        unsigned removed = 0;
        auto     next    = RemoveKnot(*active, k[first], unsigned(i - first), tolerance, &removed);
        if (!next) {
            return {};
        }
        if (removed) {
            active    = std::move(next);
            tolerance = JointTolerance(active->Controls());
        }
    }
    if (active->Controls().size() == poles.size()) {
        return {};
    }
    return active;
}

}

/**
 * @brief Charges optional joint removal by the number of interior joints times controls.
 * @param spline Source planar control record.
 * @return Saturating cost in shared control visits.
 */
std::size_t MergeCost(const ProjectedSpline& spline) noexcept {
    if (spline.degree_ < 2 ||
        std::ranges::any_of(spline.weights_, [](double w) { return w != 1.; })) {
        return 0;
    }
    const auto&    k       = spline.knots_;
    const auto     n       = spline.points_.size();
    constexpr auto maximum = std::numeric_limits<std::size_t>::max();
    if (n >= k.size() || spline.degree_ >= k.size()) {
        return maximum;
    }
    std::size_t cost     = 0;
    double      previous = k[spline.degree_];
    for (double t : k) {
        if (t > k[spline.degree_] && t < k[n] && t != previous) {
            if (cost > maximum - n) {
                return maximum;
            }
            cost += n;
            previous = t;
        }
    }
    return cost;
}

/**
 * @brief Fits each explicit spline to the requested per-piece control allowance.
 * @param spline Explicit input.
 * @param limit Maximum number of controls per piece.
 * @param merge Attempt to restore smooth polynomial joints.
 * @return Clamped records or no value on invalid inputs.
 */
std::optional<std::vector<ProjectedSpline>>
DrawingSpans(const ProjectedSpline& spline, std::size_t limit, bool merge) {
    const auto d = spline.degree_;
    if (!d || d > 9 || limit <= d) {
        return {};
    }
    const auto lifted = LiftProjection(spline);
    if (!lifted) {
        return {};
    }
    std::span<const double>     k = spline.knots_;
    std::span<const glm::dvec4> p = *lifted;
    if (k.front() != k[d] || k.back() != k[p.size()]) {
        return {};
    }
    std::optional<Curve> merged;
    if (merge && MergeCost(spline) > 0) {
        merged = Merge(spline, p);
        if (merged) {
            k = merged->Space().Knots();
            p = merged->Controls();
        }
    }

    /*
     * Cuts always fall on distinct knots. A new span starts with d+1 poles,
     * independently of the original joint multiplicity.
     */
    std::vector<ProjectedSpline> result;
    std::size_t                  count = d + 1, expanded = p.size();
    std::vector<double>          cuts;
    for (std::size_t i = d + 1; i < p.size();) {
        const auto   first = i;
        const double t     = k[i];
        while (i < p.size() && k[i] == t) {
            ++i;
        }
        const auto multiplicity = i - first;
        if (multiplicity > d || t <= k[d] || t >= k[p.size()]) {
            return {};
        }
        if (count + multiplicity > limit) {
            expanded += d - multiplicity;
            if (expanded > 131136) {
                return {};
            }
            cuts.push_back(t);
            count = d + 1;
        } else {
            count += multiplicity;
        }
    }
    std::optional<CurveData> refined;
    if (expanded != p.size()) {
        refined = RefineDrawing(d, k, p, cuts);
        if (!refined) {
            return {};
        }
        k = refined->knots_;
        p = refined->controls_;
    }
    double start = k[d];
    cuts.push_back(k[p.size()]);
    result.reserve(cuts.size());
    for (double end : cuts) {
        auto local = ClipProjection(d, k, p, {start, end});
        if (!local || local->controls_.size() > limit) {
            return {};
        }
        result.push_back(PlanarNet(std::move(*local), !merged && !spline.weights_.empty()));
        start = end;
    }
    if (merged) {
        result.front().points_.front() = spline.points_.front();
        result.back().points_.back()   = spline.points_.back();
    }
    return result;
}

}

}
