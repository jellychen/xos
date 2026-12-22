/**
 * @file offset-loop.cc
 * @brief Offsets polygonal and circular sketch walls while retaining edge slots.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "region-query.h"

#include "profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point = glm::dvec2;
using Slots = std::vector<std::optional<SketchSegment>>;

/**
 * @brief Measures the oriented parallelogram area.
 * @param a First direction.
 * @param b Second direction.
 * @return Signed determinant.
 */
double Cross(Point a, Point b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Evaluates the directed tangent of a line or circular arc.
 * @param segment Valid line or arc.
 * @param end Selects the final end.
 * @return Unit travel direction.
 */
Point Tangent(const SketchSegment& segment, bool end) noexcept {
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        const auto   delta  = (*line)[1] - (*line)[0];
        const double length = glm::length(delta);
        return length > 1.e-9 ? delta / length : Point(1., 0.);
    }
    const auto&  arc   = std::get<CircularArc>(segment);
    const double angle = arc.start_ + (end ? arc.sweep_ : 0.);
    return Point(-std::sin(angle), std::cos(angle)) * std::copysign(1., arc.sweep_);
}

/**
 * @brief Intersects two moved circles starting from the smaller radius.
 * @param a First moved arc.
 * @param b Second moved arc.
 * @param near Original corner.
 * @return Nearest crossing within the distance allowance or no value.
 */
std::optional<Point> Crossing(const CircularArc& a, const CircularArc& b, Point near) noexcept {
    const bool   ordered = a.radius_ <= b.radius_;
    const auto&  small   = ordered ? a : b;
    const auto&  big     = ordered ? b : a;
    const double r = small.radius_, s = big.radius_;
    const auto   delta  = big.center_ - small.center_;
    const double length = glm::length(delta);
    if (!(length > 1.e-12 && length <= s + r + 1.e-9 && length >= s - r - 1.e-9)) {
        return {};
    }
    const auto   u    = delta * (1. / length);
    const double x    = ((length - s) * (length + s) + r * r) / (2. * length);
    const auto   mid  = small.center_ + u * x;
    const auto   side = Point(-u.y, u.x) * std::sqrt(std::max(0., r * r - x * x));
    return glm::distance(mid + side, near) <= glm::distance(mid - side, near) ? mid + side
                                                                              : mid - side;
}

/**
 * @brief Recuts a circular chain using the original turn count at each corner.
 * @param loop Original arcs.
 * @param slots Moved circles in index order.
 * @return False when a crossing is lost or a sweep collapses.
 */
bool TrimArcs(ProfileLoop loop, Slots& slots) {
    constexpr double   kTurn = 2. * std::numbers::pi;
    std::vector<Point> angles;
    angles.reserve(loop.size());
    for (const auto& segment : loop) {
        const auto& arc = std::get<CircularArc>(segment);
        angles.emplace_back(arc.start_, arc.start_ + arc.sweep_);
    }
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const auto k = (i + loop.size() - 1) % loop.size();
        const auto u = Tangent(loop[k], true), v = Tangent(loop[i], false);
        if (std::abs(Cross(u, v)) < 1.e-6 && glm::dot(u, v) > 0.) {
            continue;
        }
        const auto& a   = std::get<CircularArc>(*slots[k]);
        const auto& b   = std::get<CircularArc>(*slots[i]);
        const auto  hit = Crossing(a, b, *SegmentPoint(loop[i], 0.));
        if (!hit) {
            return false;
        }
        const auto p = *hit - a.center_, q = *hit - b.center_;
        angles[k].y = std::atan2(p.y, p.x);
        angles[i].x = std::atan2(q.y, q.x);
    }
    for (std::size_t i = 0; i < angles.size(); ++i) {
        auto&  arc   = std::get<CircularArc>(*slots[i]);
        double sweep = angles[i].y - angles[i].x;
        sweep += std::round((arc.sweep_ - sweep) / kTurn) * kTurn;
        if (!(sweep * arc.sweep_ > 0. && std::abs(sweep) >= 1.e-9 && std::isfinite(sweep))) {
            return false;
        }
        arc.start_ = angles[i].x;
        arc.sweep_ = sweep;
    }
    return true;
}

/**
 * @brief Trims inward moving lines at their intersection or the tangent mitre.
 * @param a Incoming offset line.
 * @param b Outgoing offset line.
 * @return Common corner in the offset plane.
 */
Point Meet(const PlanarLine& a, const PlanarLine& b) noexcept {
    const auto   r = a[1] - a[0], s = b[1] - b[0];
    const double den = Cross(r, s);
    if (std::abs(den) >= 1.e-15) {
        const auto   delta = b[0] - a[0];
        const double u = Cross(delta, s) / den, v = Cross(delta, r) / den;
        if (u > 1.e-9 && u <= 1. && v >= 0. && v < 1. - 1.e-9) {
            return a[0] + r * u;
        }
    }
    const auto   u = Tangent(a, true), v = Tangent(b, false);
    const double det = Cross(u, v);
    return std::abs(det) < 1.e-12 ? b[0] : a[1] + u * (Cross(b[0] - a[1], v) / det);
}

/**
 * @brief Accumulates line and circular segment areas about a nearby origin.
 * @param segment Valid line or arc.
 * @param origin First vertex of the loop.
 * @return Signed contribution.
 */
double AreaTerm(const SketchSegment& segment, Point origin) noexcept {
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        return .5 * Cross((*line)[0] - origin, (*line)[1] - origin);
    }
    auto arc = std::get<CircularArc>(segment);
    arc.center_ -= origin;
    const auto a = SegmentPoint(arc, 0.), b = SegmentPoint(arc, 1.);
    if (!a || !b) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return .5 * Cross(*a, *b) +
           .5 * arc.radius_ * arc.radius_ * (arc.sweep_ - std::sin(arc.sweep_));
}

}

/**
 * @brief Moves a line and tangent arc loop to the right with stable segment indices.
 * @param loop Ordered input segments.
 * @param distance Signed distance to the right.
 * @return Moved segments with empty collapsed slots or no value on failure.\n * @details A zero
 * offset retains any borrowed Bezier controls.
 */
std::optional<std::vector<std::optional<SketchSegment>>> OffsetLoop(
    std::span<const SketchSegment> loop,
    double                         distance) {
    if (!std::isfinite(distance)) {
        return {};
    }
    Slots slots(loop.begin(), loop.end());
    if (distance == 0.) {
        return slots;
    }
    bool circles = true;
    for (auto& slot : slots) {
        if (!SegmentPoint(*slot, 0.) || !SegmentPoint(*slot, 1.)) {
            return {};
        }
        if (auto* arc = std::get_if<CircularArc>(&*slot)) {
            arc->radius_ += std::copysign(1., arc->sweep_) * distance;
            if (!(arc->radius_ > 1.e-6) || !SegmentPoint(*slot, 0.) || !SegmentPoint(*slot, 1.)) {
                return {};
            }
        } else if (std::holds_alternative<PlanarLine>(*slot)) {
            circles = false;
        } else {
            return {};
        }
    }
    if (circles) {
        if (!TrimArcs(loop, slots)) {
            return {};
        }
        return slots;
    }

    std::vector<std::size_t> kept(loop.size()), inward;
    std::iota(kept.begin(), kept.end(), 0);
    std::vector<PlanarLine> ends(loop.size());
    const auto              right = [&](Point t) { return Point(t.y, -t.x) * distance; };
    /*
     * Recompute neighbours after removing all inverted lines in a pass.
     * Each retry removes at least one slot, keeping original indices stable.
     */
    while (kept.size() >= 2) {
        inward.clear();
        for (std::size_t j = 0; j < kept.size(); ++j) {
            const auto   i = kept[j], k = kept[j ? j - 1 : kept.size() - 1];
            const auto   u = Tangent(loop[k], true), v = Tangent(loop[i], false);
            const double turn     = Cross(u, v);
            const bool   adjacent = (k + 1) % loop.size() == i;
            const bool   smooth   = adjacent && std::abs(turn) < 1.e-6 && glm::dot(u, v) > 0.;
            const bool   left     = std::holds_alternative<CircularArc>(loop[k]);
            const bool   next     = std::holds_alternative<CircularArc>(loop[i]);
            if (left || next) {
                if (!smooth) {
                    return {};
                }
                ends[k][1] = ends[i][0] =
                    left ? *SegmentPoint(*slots[k], 1.) : *SegmentPoint(*slots[i], 0.);
                continue;
            }
            if (!adjacent && std::abs(turn) < 1.e-9) {
                return {};
            }
            const auto p = std::get<PlanarLine>(loop[k])[1] + right(u);
            const auto q = std::get<PlanarLine>(loop[i])[0] + right(v);
            if (smooth || std::abs(turn) < 1.e-12) {
                ends[k][1] = ends[i][0] = q;
            } else if (turn * distance < 0.) {
                inward.push_back(j);
                ends[k][1] = p;
                ends[i][0] = q;
            } else {
                ends[k][1] = ends[i][0] = p + u * (Cross(q - p, v) / turn);
            }
        }
        for (auto j : inward) {
            auto& a = ends[kept[j ? j - 1 : kept.size() - 1]];
            auto& b = ends[kept[j]];
            a[1] = b[0] = Meet(a, b);
        }
        for (auto i : kept) {
            const auto& [a, b] = ends[i];
            if (const auto* line = std::get_if<PlanarLine>(&loop[i])) {
                if (glm::dot(b - a, (*line)[1] - (*line)[0]) <= 0.) {
                    slots[i].reset();
                } else {
                    slots[i] = ends[i];
                }
            } else if (!(glm::distance(*SegmentPoint(*slots[i], 0.), a) <= 1.e-6 &&
                         glm::distance(*SegmentPoint(*slots[i], 1.), b) <= 1.e-6)) {
                return {};
            }
        }
        if (std::erase_if(kept, [&](auto i) { return !slots[i]; })) {
            continue;
        }
        const auto origin = *SegmentPoint(loop.front(), 0.);
        const auto moved  = SegmentPoint(*slots[kept.front()], 0.);
        if (!moved) {
            return {};
        }
        double before = 0., after = 0.;
        for (const auto& s : loop) {
            before += AreaTerm(s, origin);
        }
        for (auto i : kept) {
            after += AreaTerm(*slots[i], *moved);
        }
        if (!std::isfinite(before) || !std::isfinite(after) ||
            std::signbit(before) != std::signbit(after) || std::abs(after) < 1.e-9) {
            return {};
        }
        return slots;
    }
    return {};
}

}
