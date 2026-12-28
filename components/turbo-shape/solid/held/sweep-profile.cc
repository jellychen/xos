/**
 * @file sweep-profile.cc
 * @brief Certifies the shared planar input of linear and rotational sheets.
 * @details Adapted from SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "sweep-profile.h"
#include "solid/construct/section.h"
#include "solid/construct/sheet-boundary.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <limits>
#include <numeric>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;

/**
 * @brief Reads one positive homogeneous pole.
 * @param pole Weighted coordinates.
 * @return Cartesian position.
 */
Point Position(glm::dvec4 pole) noexcept {
    return Point(pole) / pole.w;
}

}

/**
 * @brief Checks the total size before allocating the spatial profile.
 * @param plane World placement of the sketch.
 * @param chains Ordered segments to convert.
 * @return True after all joins are within the allowed tolerance.
 */
bool SweepProfile::Read(const PlaneForm& plane, std::span<const SketchChain> chains) {
    if (chains.empty() || chains.size() > 10000 || WorkScope::Cancelled()) {
        return false;
    }
    std::size_t count = 0;
    for (const auto& chain : chains) {
        if (chain.empty() || chain.size() > 4096) {
            return false;
        }
        count += chain.size();
    }
    /*
     * Skip allocation if the chains alone exceed the planar trace budget.
     */
    if (count > 262144) {
        return false;
    }
    chart_.frame_ = plane;
    chart_.low_   = Point(std::numeric_limits<double>::max());
    chart_.high_  = -chart_.low_;
    chains_.reserve(chains.size());
    open_.reserve(chains.size());
    curves_.reserve(count);
    for (const auto& chain : chains) {
        if (WorkScope::Cancelled() || !Add(chain) || curves_.size() > 262144) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Lifts one ordered chain and checks the joints before sharing any generators.
 * @param chain Input sketch segments.
 * @return True if the ends join within the sketch tolerance.
 */
bool SweepProfile::Add(const SketchChain& chain) {
    auto& cycle = chains_.emplace_back();
    cycle.reserve(chain.size());
    Point first{}, last{};
    for (const auto& segment : chain) {
        auto placed = SegCurve(segment, chart_.frame_);
        if (!placed) {
            return false;
        }
        auto curve = SegmentSpline(std::move(*placed));
        if (!curve) {
            return false;
        }
        const auto poles = curve->Controls();
        const auto start = Position(poles.front());
        if (cycle.empty()) {
            first = start;
        } else {
            residual_ = std::max(residual_, glm::distance(last, start));
        }
        last = Position(poles.back());
        for (const auto p : poles) {
            if (!(p.w > 0.) || !Detail::Finite(Position(p))) {
                return false;
            }
            chart_.low_  = glm::min(chart_.low_, Position(p));
            chart_.high_ = glm::max(chart_.high_, Position(p));
        }
        cycle.emplace_back(curves_.size(), true);
        curves_.push_back(std::move(*curve));
    }
    const double gap = glm::distance(first, last);
    open_.push_back(gap > 1.e-6);
    if (!open_.back()) {
        residual_ = std::max(residual_, gap);
        /*
         * A periodic generator needs two distinct rails to avoid a same-face seam.
         */
        if (chain.size() == 1) {
            const auto range  = curves_.back().Space().Range();
            auto       halves = curves_.back().Split(std::midpoint(range.x, range.y));
            if (!halves) {
                return false;
            }
            curves_.back() = std::move(halves->first);
            cycle.emplace_back(curves_.size(), true);
            curves_.push_back(std::move(halves->second));
        }
    }
    return residual_ <= 1.e-6;
}

/**
 * @brief Proves that projected control hulls of nonadjacent spans have positive clearance.
 * @param limit Requested chord bound.
 * @param resolution Model rounding and endpoint uncertainty.
 * @param result Optional storage for validated paths.
 * @return True when no folded wall, crossing or unresolved contact remains.
 */
bool SweepProfile::Check(double limit, double resolution, Paths* result) {
    Paths  paths;
    double error = 0.;
    if (!Detail::SheetBoundary(curves_, chart_, chains_, limit, paths, error, open_)) {
        return false;
    }
    if (!Separate(paths, 2. * (error + resolution))) {
        return false;
    }
    if (result) {
        *result = std::move(paths);
    }
    return true;
}

/**
 * @brief Certifies clearance after projection into a common meridian plane.
 * @param paths Projected paths without repeated loop endpoints.
 * @param epsilon Total two-sided uncertainty.
 * @return True when no separated spans can touch.
 */
bool SweepProfile::Separate(const Paths& paths, double epsilon) {
    if (paths.empty() || paths.size() != open_.size() || paths.front().empty()) {
        return false;
    }
    Detail::Section section;
    section.epsilon_   = epsilon;
    section.clearance_ = std::numeric_limits<double>::max();
    section.low_ = section.high_ = paths.front().front();
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto& path  = paths[i];
        const auto  first = Index(section.points_.size());
        for (const auto p : path) {
            section.low_  = glm::min(section.low_, p);
            section.high_ = glm::max(section.high_, p);
            section.points_.push_back(p);
            section.next_.push_back(Index(section.points_.size()));
        }
        section.next_.back() = open_[i] ? Index(section.points_.size() - 1) : first;
    }
    for (Index i = 0; i < section.points_.size(); ++i) {
        if (i != section.next_[i]) {
            const double d = glm::distance(section.points_[i], section.points_[section.next_[i]]);
            section.clearance_ = std::min(section.clearance_, d);
        }
    }
    if (!(section.clearance_ > section.epsilon_) || !Detail::Separated(section)) {
        return false;
    }
    uncertainty_ = epsilon;
    limit_       = .25 * section.clearance_;
    return true;
}

}
