/**
 * @file variable-chart.cc
 * @brief Restricts the original spline after the first boundary projection.
 * @details Adapted from SmFace::ShrinkGeometry and SmBSplineSurface::TrimWithDomain.
 * See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "variable-chart.h"

#include "variable-trace.h"
#include "solid/query/drop-schedule.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {

/**
 * @brief Parameter separation used by the native spline constructor.
 */
constexpr double kKnotTolerance = 1.2e-8;

}

std::vector<double> VariableKnotSpacing(const Basis& basis) {
    constexpr double spacing = kKnotTolerance * 1.01;
    const auto       source  = basis.Knots();
    const auto zero = 1.e-12 * (1. + std::max(std::abs(source.front()), std::abs(source.back())));
    std::vector<double> knots(source.begin(), source.end());
    for (std::size_t i = 1; i < knots.size(); ++i) {
        if (knots[i] - knots[i - 1] < zero) {
            knots[i] = knots[i - 1];
        }
    }

    /*
     * Find the end of each run before moving it. The next pair uses
     * the updated coordinate with the original multiplicity.
     */
    std::size_t first = 0;
    const auto  next  = [&](std::size_t i) {
        auto j = i + 1;
        while (j < knots.size() && knots[j] == knots[i]) {
            ++j;
        }
        return j;
    };
    for (auto i = next(0); i < knots.size();) {
        const auto end = next(i);
        if (knots[i] - knots[first] < kKnotTolerance) {
            const auto mid = (knots[first] + knots[i]) / 2.;
            if (first) {
                const auto left = end == knots.size() ? knots[i] - spacing : mid - spacing / 2.;
                std::fill_n(knots.begin() + first, i - first, left);
            }
            if (!first || end != knots.size()) {
                const auto right = first ? mid + spacing / 2. : knots[first] + spacing;
                std::fill_n(knots.begin() + i, end - i, right);
            }
        }
        first = i;
        i     = end;
    }
    return knots;
}

namespace {

/**
 * @brief Accepts the adjusted runs only when they remain a valid spline space.
 * @param basis Clamped physical parameter direction.
 * @return False if the adjustment breaks knot order or multiplicity.
 */
bool Condition(Basis& basis) {
    auto corrected = Basis::Adopt(basis.Degree(), VariableKnotSpacing(basis));
    if (!corrected) {
        return false;
    }
    basis = std::move(*corrected);
    return true;
}

}

/**
 * @brief Applies the native constructor's knot spacing only on affected supports.
 * @param surface Physical chart before projection or immediately after trimming.
 * @return Validated tensor, or an empty surface on an invalid knot adjustment.
 */
Surface VariableChart::Conditioned(const Surface& surface) {
    const auto* net = surface.ControlNet();
    if (!net) {
        return {};
    }
    for (const auto& basis : net->basis_) {
        const auto knots = basis.Knots();
        const auto limit = std::max(
            kKnotTolerance,
            1.e-12 * (1. + std::max(std::abs(knots.front()), std::abs(knots.back()))));
        for (std::size_t i = 1; i < knots.size(); ++i) {
            const auto gap = knots[i] - knots[i - 1];
            if (gap > 0. && gap < limit) {
                auto axes = net->basis_;
                if (!Condition(axes[0]) || !Condition(axes[1])) {
                    return {};
                }
                return Surface::Nurbs(Tensor{std::move(axes), net->controls_});
            }
        }
    }
    return surface;
}

bool VariableChart::Include(const Curve& edge, bool upper) {
    const auto tolerance = DropSchedule::Tolerance(support_, kVariableApproximation);
    if (!tolerance) {
        return false;
    }
    const auto& space = support_.ControlNet()->basis_;
    const auto  u = space[0].Range(), v = space[1].Range();
    glm::dvec2  peak{};
    const auto  trim = DropSchedule::Project(
        support_,
        edge,
        edge.Space().Range(),
        {u.x, v.x},
        {u.y, v.y},
        *tolerance,
        kVariableApproximation,
        nullptr,
        &peak);
    if (!trim) {
        return false;
    }
    // SmEdgeuse combines the two independent maxima before updating the edge.
    const auto gap = std::sqrt(peak.x * peak.x + peak.y * peak.y);
    if (!std::isfinite(gap) || peak.y > kVariableApproximation) {
        return false;
    }
    gaps_[upper ? 1 : 0] = gap;
    for (const auto& p : trim->Controls()) {
        range_.x = std::min(range_.x, p.x);
        range_.y = std::max(range_.y, p.x);
    }
    range_.x = std::max(range_.x, u.x);
    range_.y = std::min(range_.y, u.y);
    return range_.x < range_.y;
}

std::optional<glm::dvec2> VariableChart::Boundary(
    const Surface&              surface,
    std::span<const glm::dvec2> controls) noexcept {
    const auto* net = surface.ControlNet();
    if (!net || controls.empty() || WorkScope::Cancelled()) {
        return {};
    }
    auto low = controls.front(), high = low;
    for (const auto& point : controls) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) {
            return {};
        }
        low.x  = std::min(low.x, point.x);
        low.y  = std::min(low.y, point.y);
        high.x = std::max(high.x, point.x);
        high.y = std::max(high.y, point.y);
    }
    const auto u = net->basis_[0].Range(), v = net->basis_[1].Range();
    if (low.y > v.x || high.y < v.y) {
        return {};
    }
    const glm::dvec2 range{std::max(low.x, u.x), std::min(high.x, u.y)};
    if (!(range.x < range.y)) {
        return {};
    }
    return range;
}

bool VariableChart::Shrink() {
    auto        range = range_;
    const auto* net   = support_.ControlNet();
    if (!net || WorkScope::Cancelled() || !(range.x < range.y)) {
        return false;
    }
    const auto& basis  = net->basis_[0];
    const auto  domain = basis.Range(), cross = net->basis_[1].Range();
    if (!(domain.x <= range.x && range.y <= domain.y)) {
        return false;
    }
    const double margin = glm::length(glm::dvec2(range.y - range.x, cross.y - cross.x)) / 1000.;
    if (range.x - domain.x < margin) {
        range.x = domain.x;
    }
    if (domain.y - range.y < margin) {
        range.y = domain.y;
    }
    if (range == domain) {
        range_ = range;
        return true;
    }

    // A knot inside the requested interval must not replace its boundary.
    // Leave ten parameter tolerances or stop at the adjacent distinct knot.
    const auto   knots = basis.Knots();
    const double left = 1.e-6 * (1. + std::abs(range.x)), right = 1.e-6 * (1. + std::abs(range.y));
    auto         low = range.x, high = range.y;
    double       previous = knots.front();
    for (std::size_t i = 0; i < knots.size();) {
        const auto t = knots[i];
        do {
            ++i;
        } while (i < knots.size() && knots[i] == t);
        if (std::abs(t - low) < left) {
            low = low >= t ? t : std::max(previous, t - 10. * left);
        }
        if (std::abs(t - high) < right) {
            high = high <= t || i == knots.size() ? t : std::min(knots[i], t + 10. * right);
        }
        previous = t;
    }
    if (low > range.x) {
        low = *std::prev(std::upper_bound(knots.begin(), knots.end(), range.x));
    }
    if (high < range.y) {
        high = *std::lower_bound(knots.begin(), knots.end(), range.y);
    }
    if (high - low < left + right) {
        return false;
    }
    /*
     * TrimWithDomain constructs a fresh surface after extracting the patch.
     * Enforce spacing on that result, before checking face containment.
     */
    auto trimmed = Conditioned(support_.Segment(0, low, high));
    if (!trimmed || WorkScope::Cancelled()) {
        return false;
    }
    const auto actual = trimmed.ControlNet()->basis_[0].Range();
    if (actual.x > range.x || actual.y < range.y) {
        return false;
    }
    range_   = range;
    support_ = std::move(trimmed);
    return true;
}

}
