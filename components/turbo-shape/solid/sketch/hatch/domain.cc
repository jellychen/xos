/**
 * @file domain.cc
 * @brief Validates simple polygon loops and canonical circular regions.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "domain.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace XOS::TS::Solid::Detail::Hatch {

namespace {
/**
 * @brief Coordinates of a closed straight-edged boundary without a repeated first point.
 */
using Corners = std::span<const glm::dvec2>;

/**
 * @brief Checks segment admission before inspecting the loop representation.
 * @param piece One borrowed profile segment.
 * @throws Refusal When the geometry exceeds the hatch limits.
 */
void Validate(const SketchSegment& piece) {
    if (const auto* line = std::get_if<PlanarLine>(&piece)) {
        Require(InRange((*line)[0]) && InRange((*line)[1]), "non-finite or excessive coordinate");
        Require((*line)[0] != (*line)[1], "collapsed curve");
    } else if (const auto* arc = std::get_if<CircularArc>(&piece)) {
        Require(InRange(arc->center_), "non-finite or excessive coordinate");
        Require(arc->radius_ >= 1.e-12 && arc->radius_ <= 1.e5, "arc radius");
        Require(std::abs(arc->start_) <= 1.e6, "arc start angle");
        const double sweep = std::abs(arc->sweep_);
        Require(sweep >= 1.e-12 && sweep <= 2. * std::numbers::pi + 1.e-12, "arc sweep");
    } else {
        throw Refusal{"not supported yet: free-form hatch boundary"};
    }
}

/**
 * @brief Recognizes the original one-arc and paired-semicircle encodings.
 * @param loop Circular contour in input order.
 * @param budget Shared work allowance.
 * @return An arc carrying the common centre and radius.
 * @throws Refusal On a noncanonical representation.
 */
CircularArc ReadCircle(ProfileLoop loop, Budget& budget) {
    budget.Work();
    constexpr double           pi = std::numbers::pi, turn = 2. * pi;
    constexpr std::string_view unsupported =
        "not supported yet: noncanonical circular hatch boundary";
    Require(loop.size() == 1 || loop.size() == 2, unsupported);
    const auto* a = std::get_if<CircularArc>(&loop[0]);
    if (loop.size() == 1) {
        Require(
            a && ((a->start_ == 0. && a->sweep_ == turn) ||
                  (a->start_ == turn && a->sweep_ == -turn)),
            unsupported);
        Validate(loop[0]);
    } else {
        Validate(loop[0]);
        Validate(loop[1]);
        const auto* b = std::get_if<CircularArc>(&loop[1]);
        Require(a && b, "not supported yet: mixed circular hatch boundary");
        const auto starts = [&](double v) {
            return (a->start_ == v && b->start_ == pi) || (b->start_ == v && a->start_ == pi);
        };
        const bool positive = a->sweep_ == pi && b->sweep_ == pi && starts(0.);
        const bool negative = a->sweep_ == -pi && b->sweep_ == -pi && starts(turn);
        Require(
            a->center_ == b->center_ && a->radius_ == b->radius_ && (positive || negative),
            unsupported);
    }
    for (double x : {a->center_.x, a->center_.y}) {
        budget.Work();
        Require(
            Bound::Sum(x, -a->radius_).lo_ >= -1.e5 && Bound::Sum(x, a->radius_).hi_ <= 1.e5,
            "circular hatch boundary exceeds coordinate limit");
    }
    return *a;
}

/**
 * @brief Tests the closed extent of a segment.
 * @param p Candidate point.
 * @param a First end.
 * @param b Last end.
 * @return True if neither coordinate falls outside the extent.
 */
bool Within(glm::dvec2 p, glm::dvec2 a, glm::dvec2 b) noexcept {
    return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) && p.y >= std::min(a.y, b.y) &&
           p.y <= std::max(a.y, b.y);
}

/**
 * @brief Tests closed segment intersection including contact and collinearity.
 * @param a First start.
 * @param b First end.
 * @param c Second start.
 * @param d Second end.
 * @return True for a shared point.
 * @throws Refusal On uncertain orientation.
 */
bool Touch(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, glm::dvec2 d) {
    for (int j = 0; j < 2; ++j) {
        if (std::max(a[j], b[j]) < std::min(c[j], d[j]) ||
            std::max(c[j], d[j]) < std::min(a[j], b[j])) {
            return false;
        }
    }
    const int u = Orient(a, b, c), v = Orient(a, b, d), s = Orient(c, d, a), t = Orient(c, d, b);
    return (!u && Within(c, a, b)) || (!v && Within(d, a, b)) || (!s && Within(a, c, d)) ||
           (!t && Within(b, c, d)) || (u * v < 0 && s * t < 0);
}

/**
 * @brief Checks every pair of edges within one loop or across separate loops.
 * @param first First polygon.
 * @param second Second polygon or the same range.
 * @param budget Shared work allowance.
 * @throws Refusal On backtracking, contact or self-intersection.
 */
void CheckEdges(Corners first, Corners second, Budget& budget) {
    const bool same = first.data() == second.data();
    for (std::size_t i = 0; i < first.size(); ++i) {
        const auto a = first[i], b = first[i + 1 == first.size() ? 0 : i + 1];
        for (std::size_t j = same ? i + 1 : 0; j < second.size(); ++j) {
            budget.Work();
            const auto c = second[j], d = second[j + 1 == second.size() ? 0 : j + 1];
            if (same && (j == i + 1 || (i == 0 && j + 1 == first.size()))) {
                const bool forward = j == i + 1;
                const auto p = forward ? a : c, q = forward ? b : d, r = forward ? d : b;
                Require(
                    Orient(p, q, r) != 0 || Within(q, p, r), "overlapping adjacent boundary edges");
            } else {
                Require(
                    !Touch(a, b, c, d),
                    same ? "boundary is not a simple loop"
                         : "region boundaries touch or intersect");
            }
        }
    }
}

/**
 * @brief Tests strict containment after boundary separation has been established.
 * @param points Polygon corners.
 * @param p Point of the other contour.
 * @param budget Shared work allowance.
 * @return Odd ray parity.
 * @throws Refusal On ambiguous contact.
 */
bool Inside(Corners points, glm::dvec2 p, Budget& budget) {
    bool parity = false;
    for (std::size_t i = 0; i < points.size(); ++i) {
        budget.Work();
        const auto a = points[i], b = points[i + 1 == points.size() ? 0 : i + 1];
        const bool crosses = (a.y > p.y) != (b.y > p.y);
        if (crosses || Within(p, a, b)) {
            const int side = Orient(a, b, p);
            Require(side != 0 || !Within(p, a, b), "region boundaries touch");
            parity ^= crosses && ((side > 0) == (b.y > a.y));
        }
    }
    return parity;
}
}

/**
 * @brief Checks supported region layouts and rejects uncertain topology.
 * @param region Borrowed profile for the duration of construction.
 * @param budget Shared work allowance.
 * @throws Refusal On unsupported or invalid boundaries.
 */
Domain::Domain(const ProfileRegion& region, Budget& budget) {
    const bool round =
        !region.outer_.empty() && std::holds_alternative<CircularArc>(region.outer_.front());
    Require(
        region.holes_.size() <= (round ? 1 : Hatching::kMaxInputPieces / 3),
        round ? "not supported yet: multiple circular hatch holes" : "too many region holes");
    const auto  loop   = [&](std::size_t i) { return i ? region.holes_[i - 1] : region.outer_; };
    const auto  count  = 1 + region.holes_.size();
    std::size_t pieces = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto size = loop(i).size();
        Require(size <= Hatching::kMaxInputPieces - pieces, "input piece budget exhausted");
        pieces += size;
    }
    if (round) {
        budget.Work(1 + pieces);
        circle_count_ = count;
        for (std::size_t i = 0; i < count; ++i) {
            circles_[i] = ReadCircle(loop(i), budget);
        }
        if (count > 1) {
            budget.Work();
            Require(
                circles_[0].center_ == circles_[1].center_,
                "not supported yet: eccentric circular hatch hole");
            Require(
                circles_[1].radius_ < circles_[0].radius_,
                "circular hatch hole must be strictly inside outer circle");
        }
        return;
    }

    corners_.reserve(pieces);
    ends_.reserve(count);
    const auto points = [&](std::size_t i) {
        const std::size_t begin = i ? ends_[i - 1] : 0;
        return Corners(corners_).subspan(begin, ends_[i] - begin);
    };
    for (std::size_t i = 0; i < count; ++i) {
        const auto parts = loop(i);
        budget.Work(parts.size());
        Require(parts.size() >= 3, "a polygon loop needs at least three edges");
        for (std::size_t j = 0; j < parts.size(); ++j) {
            Validate(parts[j]);
            const auto* edge = std::get_if<PlanarLine>(&parts[j]);
            const auto* next = std::get_if<PlanarLine>(&parts[j + 1 == parts.size() ? 0 : j + 1]);
            Require(edge && next, "not supported yet: non-Line hatch boundary");
            Require((*edge)[1] == (*next)[0], "hatch boundary must be exactly closed");
            corners_.push_back((*edge)[0]);
        }
        ends_.push_back(corners_.size());
        CheckEdges(points(i), points(i), budget);
    }
    for (std::size_t i = 1; i < count; ++i) {
        const auto hole = points(i);
        CheckEdges(points(0), hole, budget);
        Require(
            Inside(points(0), hole.front(), budget), "hole is not strictly inside outer boundary");
        for (std::size_t j = i + 1; j < count; ++j) {
            const auto other = points(j);
            CheckEdges(hole, other, budget);
            Require(
                !Inside(hole, other.front(), budget) && !Inside(other, hole.front(), budget),
                "holes must not overlap or nest");
        }
    }
    projected_.resize(pieces);
}

namespace {
/**
 * @brief Verifies a rounded square root on one requested side.
 * @param value Nonnegative endpoint.
 * @param upper Select an upper bound.
 * @param budget Shared work allowance.
 * @return Certified endpoint.
 * @throws Refusal If four successive candidates fail.
 */
double RootEnd(double value, bool upper, Budget& budget) {
    budget.Work();
    double result = std::sqrt(value);
    for (int i = 0; i < 4; ++i) {
        budget.Work();
        const auto square = Bound::Product(result, result);
        if (upper ? square.lo_ >= value : square.hi_ <= value) {
            return result;
        }
        result = std::nextafter(
            result,
            upper ? std::numeric_limits<double>::infinity()
                  : -std::numeric_limits<double>::infinity());
    }
    throw Refusal{"unresolved clipping arithmetic"};
}

/**
 * @brief Bounds the reach of a chord using outward rounding.
 * @param square Squared reach.
 * @param budget Shared work allowance.
 * @return Verified lower and upper radii.
 * @throws Refusal On an unresolved discriminant.
 */
Bound Root(Bound square, Budget& budget) {
    budget.Work();
    Require(square.lo_ >= 0.);
    return {RootEnd(square.lo_, false, budget), RootEnd(square.hi_, true, budget)};
}
}

/**
 * @brief Projects corners once per family, or bounds a circular region analytically.
 * @param frame Validated drawing frame.
 * @param budget Shared work allowance.
 * @return Lowest and highest possible normal coordinates.
 * @throws Refusal If the bounds are unresolved.
 */
std::pair<double, double> Domain::Prepare(const Frame& frame, Budget& budget) {
    if (circle_count_) {
        budget.Work(2);
        const auto height = frame.Project(circles_[0].center_).second;
        const auto radius = Root(frame.RadiusSquared(circles_[0].radius_), budget);
        budget.Work();
        return {height.Sub(radius).lo_, height.Add(radius).hi_};
    }
    /*
     * Each corner's projection is independent of the line number. Keep the
     * original per-member charges so caching never changes the refusal boundary.
     */
    double low = std::numeric_limits<double>::infinity(), high = -low;
    for (std::size_t i = 0; i < corners_.size(); ++i) {
        budget.Work();
        const auto [t, h] = frame.Project(corners_[i]);
        projected_[i]     = {t, h, {}, 0};
        low               = std::min(low, h.lo_);
        high              = std::max(high, h.hi_);
    }
    return {low, high};
}

/**
 * @brief Appends an event with both event and work charges.
 * @param event Single contact on the current member.
 * @param budget Remaining allowances.
 * @throws Refusal If a counter is exhausted.
 */
void Domain::Record(const Event& event, Budget& budget) {
    budget.Event();
    budget.Work();
    events_.push_back(event);
}

/**
 * @brief Generates analytic contacts for a disk or concentric annulus.
 * @param frame Current family frame.
 * @param offset Member height enclosure.
 * @param budget Remaining allowances.
 * @throws Refusal When tangency cannot be decided.
 */
void Domain::CircleEvents(const Frame& frame, Bound offset, Budget& budget) {
    budget.Work();
    for (std::size_t i = 0; i < circle_count_; ++i) {
        budget.Work();
        const auto [center, height] = frame.Project(circles_[i].center_);
        budget.Work();
        const auto distance = offset.Sub(height);
        const auto discriminant =
            frame.RadiusSquared(circles_[i].radius_).Sub(distance.Mul(distance));
        budget.Work();
        const int sign = discriminant.Sign();
        if (sign == 0) {
            Record({center, 2 * i, Event::Kind::CIRCLE, false, 0}, budget);
        } else if (sign > 0) {
            const auto reach = Root(discriminant, budget);
            budget.Work(2);
            const auto left = center.Sub(reach), right = center.Add(reach);
            Record({left, 2 * i, Event::Kind::CIRCLE, true, 0}, budget);
            Record({right, 2 * i + 1, Event::Kind::CIRCLE, true, 0}, budget);
        }
    }
}

/**
 * @brief Generates oriented crossings, contacts and coincident intervals.
 * @param offset Member height enclosure.
 * @param budget Remaining allowances.
 * @throws Refusal When a side or an end cannot be resolved.
 */
void Domain::PolygonEvents(Bound offset, Budget& budget) {
    const auto vertex = [&](std::size_t i, bool toggle, int delta) {
        Record({projected_[i].along_, i, Event::Kind::VERTEX, toggle, delta, corners_[i]}, budget);
    };
    std::size_t begin = 0;
    for (const auto end : ends_) {
        for (std::size_t i = begin; i < end; ++i) {
            budget.Work();
            auto& p     = projected_[i];
            p.relative_ = p.height_.Sub(offset);
            p.side_     = p.relative_.Sign();
            if (!p.side_) {
                vertex(i, false, 0);
            }
        }
        for (std::size_t i = begin; i < end; ++i) {
            budget.Work();
            const auto  j = i + 1 == end ? begin : i + 1;
            const auto& a = projected_[i];
            const auto& b = projected_[j];
            if (!a.side_ && !b.side_) {
                const bool forward = a.along_.hi_ < b.along_.lo_;
                Require(forward || b.along_.hi_ < a.along_.lo_);
                vertex(forward ? i : j, false, 1);
                vertex(forward ? j : i, false, -1);
            } else if ((a.side_ > 0) != (b.side_ > 0)) {
                if (!a.side_ || !b.side_) {
                    vertex(!a.side_ ? i : j, true, 0);
                } else {
                    const auto ratio = a.relative_.Negated().Div(b.relative_.Sub(a.relative_));
                    const auto along = a.along_.Add(b.along_.Sub(a.along_).Mul(ratio));
                    Record(
                        {along,
                         i,
                         Event::Kind::EDGE,
                         true,
                         0,
                         corners_[a.side_ < 0 ? i : j],
                         corners_[a.side_ < 0 ? j : i]},
                        budget);
                }
            }
        }
        begin = end;
    }
}

/**
 * @brief Finds the material windows on a member.
 * @param frame Current family frame.
 * @param offset Exact enclosure of the member offset.
 * @param budget Shared work allowance.
 * @return Span valid until the next clip.
 * @throws Refusal On uncertainty or resource limits.
 */
std::span<const Window> Domain::Clip(const Frame& frame, Bound offset, Budget& budget) {
    budget.Work();
    events_.clear();
    if (circle_count_) {
        CircleEvents(frame, offset, budget);
    } else {
        PolygonEvents(offset, budget);
    }
    Sweep(events_, windows_, budget);
    return windows_;
}

}
