/**
 * @file profile.cc
 * @brief Evaluates planar profiles and bounds their support.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "profile.h"
#include "profile-spans.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using UV   = glm::dvec2;
using H    = glm::dvec3;
using Net  = Detail::ProfileNet;
using Span = std::span<const H>;

constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Tests both planar coordinates.
 * @param p Candidate.
 * @return True for finite points.
 */
bool Finite(UV p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y);
}

/**
 * @brief Converts a weighted control to Euclidean coordinates.
 * @param p Homogeneous point.
 * @return Unweighted point.
 */
UV Project(H p) noexcept {
    return UV(p) / p.z;
}

/**
 * @brief Evaluates an angular arc at an absolute angle.
 * @param a Circle data.
 * @param angle Angle in radians.
 * @return Point on the support.
 */
UV AtAngle(const CircularArc& a, double angle) noexcept {
    return a.center_ + a.radius_ * UV(std::cos(angle), std::sin(angle));
}

/**
 * @brief Writes one noncircular control hull into caller storage.
 * @param segment Sketch primitive.
 * @param net Local storage.
 * @return Positive finite controls or an empty span.
 */
Span Controls(const SketchSegment& segment, Net& net) noexcept {
    std::span<const UV> points;
    if (const auto* c = std::get_if<ConicSegment>(&segment)) {
        const double w = c->weight_;
        if (!(w > 0. && std::isfinite(w) && Finite(c->start_) && Finite(c->end_) &&
              Finite(w * c->apex_))) {
            return {};
        }
        net[0] = H(c->start_, 1.);
        net[1] = H(w * c->apex_, w);
        net[2] = H(c->end_, 1.);
        return {net.data(), 3};
    }
    if (const auto* l = std::get_if<PlanarLine>(&segment)) {
        points = *l;
    } else if (const auto* cubic = std::get_if<PlanarCubic>(&segment)) {
        points = *cubic;
    } else if (const auto* bezier = std::get_if<std::span<const UV>>(&segment)) {
        points = *bezier;
    }
    if (points.size() < 2 || points.size() > net.size()) {
        return {};
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (!Finite(points[i])) {
            return {};
        }
        net[i] = H(points[i], 1.);
    }
    return {net.data(), points.size()};
}

/**
 * @brief Specifies how to continue a rational hull traversal.
 */
enum class Visit {
    DONE,
    DIVIDE,
    FAIL
};

/**
 * @brief Subdivides only unresolved hulls, visiting the right half first.
 * @param points Current controls.
 * @param inspect Hull predicate.
 * @param depth Remaining levels.
 * @return Whether every piece was certified.
 */
template <class Inspector>
bool VisitHull(Span points, const Inspector& inspect, unsigned depth) noexcept {
    const auto visit = inspect(points);
    if (visit != Visit::DIVIDE || depth == 0) {
        return visit == Visit::DONE;
    }
    Net left, right;
    Detail::SplitSpan(points, left, right);
    const auto n = points.size();
    return VisitHull(Span(right.data(), n), inspect, depth - 1) &&
           VisitHull(Span(left.data(), n), inspect, depth - 1);
}

/**
 * @brief Bounds the maximum support value to the requested absolute precision.
 * @param net Positive homogeneous controls.
 * @param direction Projection direction.
 * @param epsilon Requested accuracy.
 * @return Certified estimate or refusal.
 */
std::optional<double> Maximum(Span net, UV direction, double epsilon) noexcept {
    unsigned   work    = 4096;
    double     best    = -std::numeric_limits<double>::infinity();
    const auto inspect = [&](Span controls) {
        if (work == 0) {
            return Visit::FAIL;
        }
        --work;
        double bound = best;
        for (std::size_t i = 0; i < controls.size(); ++i) {
            const double x = glm::dot(Project(controls[i]), direction);
            if (!std::isfinite(x)) {
                return Visit::FAIL;
            }
            if (!i || i + 1 == controls.size()) {
                best = std::max(best, x);
            }
            bound = std::max(bound, x);
        }
        return bound <= best + epsilon ? Visit::DONE : Visit::DIVIDE;
    };
    if (!VisitHull(net, inspect, 64)) {
        return {};
    }
    return best;
}

/**
 * @brief Accumulates ray parity without decisions near a boundary.
 * @param net Positive rational span.
 * @param point Probe position.
 * @param odd Running crossing parity.
 * @return Whether the ray was resolved.
 */
bool Accumulate(Span net, UV point, bool& odd) noexcept {
    constexpr double e       = 16. * std::numeric_limits<double>::epsilon();
    const auto       inspect = [&](Span controls) {
        UV low = Project(controls.front()), high = low;
        for (auto p : controls) {
            const auto q = Project(p);
            if (!Finite(q) || !std::isfinite(p.z)) {
                return Visit::FAIL;
            }
            low  = glm::min(low, q);
            high = glm::max(high, q);
        }
        const auto   m = glm::max(glm::abs(point), glm::max(glm::abs(low), glm::abs(high)));
        const double margin = e / (1. - e) * std::max(m.x, m.y);
        if (low.y > point.y + margin || high.y < point.y - margin || high.x < point.x - margin) {
            return Visit::DONE;
        }
        if (low.x <= point.x + margin) {
            return Visit::DIVIDE;
        }
        odd ^= (Project(controls.front()).y > point.y) != (Project(controls.back()).y > point.y);
        return Visit::DONE;
    };
    return VisitHull(net, inspect, 48);
}

/**
 * @brief Visits a primitive without closing its endpoints or inserting joins.
 * @param segment Single input piece.
 * @param append Consumer of each contiguous homogeneous span.
 * @return True when all spans are valid and accepted.
 */
template <class Visitor>
bool VisitSegment(const SketchSegment& segment, const Visitor& append) {
    const auto* arc = std::get_if<CircularArc>(&segment);
    if (!arc) {
        Net        net;
        const auto controls = Controls(segment, net);
        return !controls.empty() && append(controls);
    }
    if (!(std::abs(arc->sweep_) <= 2. * kTurn)) {
        return false;
    }
    const int n = std::max(1, static_cast<int>(std::ceil(std::abs(arc->sweep_) / (.25 * kTurn))));
    const double step = arc->sweep_ / n, w = std::cos(.5 * step);
    for (int i = 0; i < n; ++i) {
        const double a    = arc->start_ + i * step;
        const auto   mid  = a + .5 * step;
        const auto   apex = arc->center_ + UV(std::cos(mid), std::sin(mid)) * (arc->radius_ / w);
        if (!append(std::array{
                H(AtAngle(*arc, a), 1.), H(w * apex, w), H(AtAngle(*arc, a + step), 1.)})) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Visits each rational span and any chords needed to close gaps.
 * @param loop Ordered sketch segments.
 * @param visit Consumer called synchronously for each span.
 * @return True when every span was read and accepted.
 */
template <class Visitor>
bool VisitLoop(std::span<const SketchSegment> loop, const Visitor& visit) {
    std::optional<H> first;
    H                end{};
    const auto       append = [&](Span hull) {
        if (hull.empty()) {
            return false;
        }
        if (!first) {
            first = hull.front();
        } else if (end != hull.front() && !visit(std::array{end, hull.front()})) {
            return false;
        }
        end = hull.back();
        return visit(hull);
    };
    for (const auto& segment : loop) {
        if (!VisitSegment(segment, append)) {
            return false;
        }
    }
    if (first && end != *first && !visit(std::array{end, *first})) {
        return false;
    }
    return true;
}

}

/**
 * @brief Returns the homogeneous Bezier spans of a single open segment.
 * @param segment Analytic or polynomial sketch primitive.
 * @return Control nets in travel order or no value for invalid input.
 */
std::optional<std::vector<std::vector<glm::dvec3>>> SegmentSpans(const SketchSegment& segment) {
    std::vector<std::vector<H>> result;
    if (!VisitSegment(segment, [&](Span net) {
            for (const auto& p : net) {
                if (!Finite(UV(p)) || !std::isfinite(p.z)) {
                    return false;
                }
            }
            result.emplace_back(net.begin(), net.end());
            return true;
        })) {
        return {};
    }
    return result;
}

/**
 * @brief Reads rational spans and explicit joins in contour order.
 * @param loop Ordered sketch segments.
 * @param spans Destination, valid only on success.
 * @return False for invalid controls or an unrepresentable arc.
 */
bool Detail::AppendSpans(
    std::span<const SketchSegment>        loop,
    std::vector<std::vector<glm::dvec3>>& spans) {
    return VisitLoop(loop, [&](Span net) {
        for (auto p : net) {
            if (!(p.z > 0. && std::isfinite(p.z) && Finite(Project(p)))) {
                return false;
            }
        }
        spans.emplace_back(net.begin(), net.end());
        return true;
    });
}

/**
 * @brief Splits a rational span at its parameter midpoint.
 * @param points Two to ten homogeneous controls.
 * @param left First half.
 * @param right Second half.
 */
void Detail::SplitSpan(Span points, ProfileNet& left, ProfileNet& right) noexcept {
    std::copy(points.begin(), points.end(), left.begin());
    const auto n = points.size();
    right[n - 1] = left[n - 1];
    for (std::size_t i = 1; i < n; ++i) {
        for (std::size_t j = n - 1; j >= i; --j) {
            left[j] = .5 * (left[j] + left[j - 1]);
        }
        right[n - 1 - i] = left[n - 1];
    }
}

/**
 * @brief Evaluates a segment with angle-linear arc parameters.
 * @param segment Planar primitive.
 * @param t Local parameter, normally in the unit interval.
 * @return Finite point or no value on invalid input.
 */
std::optional<glm::dvec2> SegmentPoint(const SketchSegment& segment, double t) noexcept {
    UV point;
    if (const auto* arc = std::get_if<CircularArc>(&segment)) {
        point = AtAngle(*arc, arc->start_ + t * arc->sweep_);
    } else {
        Net  net;
        auto n = Controls(segment, net).size();
        if (n < 2) {
            return {};
        }
        if (t == 0. || t == 1.) {
            return Project(net[t == 0. ? 0 : n - 1]);
        }
        while (--n) {
            for (std::size_t i = 0; i < n; ++i) {
                net[i] += (net[i + 1] - net[i]) * t;
            }
        }
        point = Project(net[0]);
    }
    if (!Finite(point)) {
        return {};
    }
    return point;
}

/**
 * @brief Measures the support interval of a region along a unit vector.
 * @param outer Outer boundary without interior holes.
 * @param direction Unit direction.
 * @param epsilon Positive absolute target for curved spans.
 * @return Minimum and maximum, or no value if unresolved.
 */
std::optional<glm::dvec2> RegionExtentAlong(
    std::span<const SketchSegment> outer,
    glm::dvec2                     direction,
    double                         epsilon) noexcept {
    if (outer.empty() ||
        !(std::abs(glm::length(direction) - 1.) <= 8. * std::numeric_limits<double>::epsilon() &&
          epsilon > 0. && std::isfinite(epsilon))) {
        return {};
    }
    UV result(-std::numeric_limits<double>::infinity());
    for (const auto& segment : outer) {
        Net         net;
        const auto* arc  = std::get_if<CircularArc>(&segment);
        const auto  hull = Controls(segment, net);
        if (arc) {
            if (!(arc->radius_ > 0. && std::isfinite(arc->radius_) && Finite(arc->center_) &&
                  std::isfinite(arc->start_ + arc->sweep_))) {
                return {};
            }
        } else if (hull.empty()) {
            return {};
        }
        for (int i = 0; i < 2; ++i) {
            const auto d = i ? direction : -direction;
            if (arc) {
                double delta = std::fmod(
                    (std::atan2(d.y, d.x) - arc->start_) * std::copysign(1., arc->sweep_), kTurn);
                if (delta < 0.) {
                    delta += kTurn;
                }
                const double value =
                    delta <= std::abs(arc->sweep_)
                        ? glm::dot(d, arc->center_) + arc->radius_
                        : std::max(
                              glm::dot(d, AtAngle(*arc, arc->start_)),
                              glm::dot(d, AtAngle(*arc, arc->start_ + arc->sweep_)));
                if (!std::isfinite(value)) {
                    return {};
                }
                result[i] = std::max(result[i], value);
            } else {
                const auto value = Maximum(hull, d, epsilon);
                if (!value) {
                    return {};
                }
                result[i] = std::max(result[i], *value);
            }
        }
    }
    return UV(-result.x, result.y);
}

/**
 * @brief Classifies a point by ray parity, including chords across gaps.
 * @param loop Ordered sketch segments.
 * @param point Query in sketch space.
 * @return Interior parity or no decision on an unresolved boundary.
 */
std::optional<bool> LoopHolds(std::span<const SketchSegment> loop, glm::dvec2 point) noexcept {
    if (!Finite(point)) {
        return {};
    }
    bool odd = false;
    if (!VisitLoop(loop, [&](Span net) { return Accumulate(net, point, odd); })) {
        return {};
    }
    return odd;
}

}
