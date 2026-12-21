/**
 * @file proximity.cc
 * @brief Compares bounded lines, arcs and their supporting curves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "proximity.h"

#include "profile.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using UV               = glm::dvec2;
using Loop             = std::span<const SketchSegment>;
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Computes the planar determinant.
 * @param a First vector.
 * @param b Second vector.
 * @return Signed double area.
 */
double Cross(UV a, UV b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Measures positive angular progress from an arc start.
 * @param arc Directed arc.
 * @param v Vector from its center.
 * @return Wrapped angle.
 */
double Travel(const CircularArc& arc, UV v) noexcept {
    const double angle =
        std::fmod((std::atan2(v.y, v.x) - arc.start_) * std::copysign(1., arc.sweep_), kTurn);
    return angle < 0. ? angle + kTurn : angle;
}

/**
 * @brief Projects a point onto the line, optionally clamping to its endpoints.
 * @param line Line support.
 * @param p Query.
 * @param bounded Restrict the foot to the segment.
 * @return Nearest point.
 */
UV Foot(const PlanarLine& line, UV p, bool bounded) noexcept {
    const auto   d      = line[1] - line[0];
    const double length = glm::dot(d, d);
    if (length == 0.) {
        return line[0];
    }
    const double t = glm::dot(p - line[0], d) / length;
    if (bounded && (t <= 0. || t >= 1.)) {
        return line[t >= 1.];
    }
    return line[0] + d * t;
}

/**
 * @brief Finds both intersections of a line and a full circle.
 * @param line Line support.
 * @param arc Circle support.
 * @return Up to two points including double tangencies.
 */
SupportHits LineCircle(const PlanarLine& line, const CircularArc& arc) noexcept {
    const auto   d    = line[1] - line[0];
    const auto   foot = Foot(line, arc.center_, false), offset = foot - arc.center_;
    const double h2 = arc.radius_ * arc.radius_ - glm::dot(offset, offset);
    if (h2 < 0. || d == UV{}) {
        return {};
    }
    const auto v = d * (std::sqrt(h2) / glm::length(d));
    return {
        {foot + v, foot - v},
        2
    };
}

/**
 * @brief Tests a point against separate radial and tangential tolerances.
 * @param s Bounded primitive.
 * @param p Probe.
 * @param tol Distance threshold.
 * @return Whether the point is on the segment.
 */
bool OnSegment(const SketchSegment& s, UV p, double tol) noexcept {
    if (const auto* l = std::get_if<PlanarLine>(&s)) {
        return glm::distance(Foot(*l, p, true), p) <= tol;
    }
    const auto& arc = std::get<CircularArc>(s);
    const auto  v   = p - arc.center_;
    if (std::abs(glm::length(v) - arc.radius_) > tol) {
        return false;
    }
    const double angle = Travel(arc, v), slack = tol / arc.radius_;
    return angle <= std::abs(arc.sweep_) + slack || angle >= kTurn - slack;
}

/**
 * @brief Finds additional support contacts after removing a known shared root.
 * @param a First segment.
 * @param b Second segment.
 * @param join Known shared endpoint.
 * @param tol Spatial slack.
 * @return Candidate positions including closest approaches at tangency.
 */
SupportHits Contacts(
    const SketchSegment& a,
    const SketchSegment& b,
    std::optional<UV>    join,
    double               tol) noexcept {
    const auto* x = std::get_if<PlanarLine>(&a);
    const auto* y = std::get_if<PlanarLine>(&b);
    if (x && y) {
        const auto d = (*x)[1] - (*x)[0], e = (*y)[1] - (*y)[0];
        if (std::abs(Cross(d, e)) <= 1.e-14 * glm::length(d) * glm::length(e)) {
            return {};
        }
        return SegmentCrossings(a, b);
    }
    if (x || y) {
        const auto&  l   = x ? *x : *y;
        const auto&  arc = std::get<CircularArc>(x ? b : a);
        const auto   d = l[1] - l[0], v = l[0] - arc.center_;
        const double len = glm::dot(d, d);
        if (!(len > 0.)) {
            return {};
        }
        const double twice = 2. * glm::dot(v, d);
        if (join) {
            const double t = glm::distance(l[0], *join) <= tol ? 0. : 1.;
            return {{l[0] + d * (-twice / len - t)}, 1};
        }
        const double delta =
            twice * twice - 4. * len * (glm::dot(v, v) - arc.radius_ * arc.radius_);
        const double root = std::sqrt(std::max(0., delta));
        return {
            {l[0] + d * ((-twice - root) / (2. * len)), l[0] + d * ((-twice + root) / (2. * len))},
            2
        };
    }
    const auto&  first  = std::get<CircularArc>(a);
    const auto&  second = std::get<CircularArc>(b);
    const auto   d      = second.center_ - first.center_;
    const double length = glm::length(d), r = first.radius_, s = second.radius_;
    if (length == 0. || (length <= tol && std::abs(r - s) <= tol)) {
        return {};
    }
    if (join) {
        const auto foot = first.center_ + d * (glm::dot(*join - first.center_, d) / glm::dot(d, d));
        return {{2. * foot - *join}, 1};
    }
    const double t = (length * length + r * r - s * s) / (2. * length);
    const auto   u = d / length, mid = first.center_ + u * t;
    const auto   n = UV(-u.y, u.x) * std::sqrt(std::max(0., r * r - t * t));
    return {
        {mid + n, mid - n},
        2
    };
}

/**
 * @brief Measures directed nearest candidates including normal extrema.
 * @param a Source primitive.
 * @param b Target primitive.
 * @param tol Endpoint slack.
 * @return Smallest candidate distance.
 */
double From(const SketchSegment& a, const SketchSegment& b, double tol) noexcept {
    double     best     = std::numeric_limits<double>::infinity();
    const auto consider = [&](UV p) {
        const auto gap = SegmentDistance(a, p);
        if (gap && *gap <= tol) {
            if (const auto distance = SegmentDistance(b, p)) {
                best = std::min(best, *distance);
            }
        }
    };
    for (double t : {0., 1.}) {
        if (const auto p = SegmentPoint(a, t)) {
            consider(*p);
        }
    }
    if (const auto* arc = std::get_if<CircularArc>(&a)) {
        const auto* line = std::get_if<PlanarLine>(&b);
        if (line && (*line)[0] == (*line)[1]) {
            return best;
        }
        const auto target =
            line ? Foot(*line, arc->center_, false) : std::get<CircularArc>(b).center_;
        const auto   v      = target - arc->center_;
        const double length = glm::length(v);
        if (length > 0. && std::isfinite(length)) {
            const auto r = v * (1. / length) * arc->radius_;
            consider(arc->center_ + r);
            consider(arc->center_ - r);
        }
    }
    return best;
}

/**
 * @brief Tests coverage by the union of coincident parameter intervals.
 * @param a Segment to cover.
 * @param others Possible covering segments.
 * @param tol Spatial slack.
 * @param scratch Reused intervals.
 * @return Whether the intervals cover the full segment.
 */
bool Covered(const SketchSegment& a, Loop others, double tol, std::vector<UV>& scratch) {
    scratch.clear();
    double length, slack;
    if (const auto* line = std::get_if<PlanarLine>(&a)) {
        const auto p = (*line)[0], q = (*line)[1];
        length = glm::distance(p, q);
        slack  = tol;
        if (length <= slack) {
            return true;
        }
        const auto d = (q - p) / length;
        for (const auto& s : others) {
            const auto* l = std::get_if<PlanarLine>(&s);
            if (!l || (*l)[0] == (*l)[1]) {
                continue;
            }
            const auto u = (*l)[0], v = (*l)[1], e = glm::normalize(v - u);
            if (std::abs(Cross(d, u - p)) <= tol && std::abs(Cross(d, v - p)) <= tol &&
                std::abs(Cross(e, p - u)) <= tol && std::abs(Cross(e, q - u)) <= tol) {
                const double x = glm::dot(u - p, d), y = glm::dot(v - p, d);
                scratch.emplace_back(std::min(x, y), std::max(x, y));
            }
        }
    } else {
        const auto& arc = std::get<CircularArc>(a);
        if (!(arc.radius_ > 0.)) {
            return false;
        }
        length = std::abs(arc.sweep_);
        slack  = tol / arc.radius_;
        for (const auto& s : others) {
            const auto* b = std::get_if<CircularArc>(&s);
            if (!b ||
                glm::distance(arc.center_, b->center_) + std::abs(arc.radius_ - b->radius_) > tol) {
                continue;
            }
            const auto start = SegmentPoint(s, 0.);
            if (!start) {
                return false;
            }
            const double t = Travel(arc, *start - arc.center_), width = std::abs(b->sweep_);
            const double low = std::signbit(arc.sweep_) == std::signbit(b->sweep_) ? t : t - width;
            for (double shift : {-kTurn, 0., kTurn}) {
                scratch.emplace_back(low + shift, low + width + shift);
            }
        }
    }
    std::sort(scratch.begin(), scratch.end(), [](UV x, UV y) { return x.x < y.x; });
    double reach = 0.;
    for (auto span : scratch) {
        if (span.x > reach + slack) {
            break;
        }
        reach = std::max(reach, span.y);
    }
    return reach >= length - slack;
}

}

/**
 * @brief Measures point distance to a bounded line or circular arc.
 * @param segment Bounded primitive.
 * @param point Planar probe.
 * @return Finite distance, absent for unsupported curves.
 */
std::optional<double> SegmentDistance(const SketchSegment& segment, glm::dvec2 point) noexcept {
    double distance;
    if (const auto* line = std::get_if<PlanarLine>(&segment)) {
        distance = glm::distance(point, Foot(*line, point, true));
    } else if (const auto* arc = std::get_if<CircularArc>(&segment)) {
        const auto v = point - arc->center_;
        if (v == UV{} || Travel(*arc, v) <= std::abs(arc->sweep_)) {
            distance = std::abs(glm::length(v) - arc->radius_);
        } else {
            const auto start = SegmentPoint(segment, 0.), end = SegmentPoint(segment, 1.);
            if (!start || !end) {
                return {};
            }
            distance = std::min(glm::distance(point, *start), glm::distance(point, *end));
        }
    } else {
        return {};
    }
    if (!std::isfinite(distance)) {
        return {};
    }
    return distance;
}

/**
 * @brief Intersects infinite line or circle supports without trimming.
 * @param a First support.
 * @param b Second support.
 * @return Ordered intersections, empty for unsupported or coincident supports.
 */
SupportHits SegmentCrossings(const SketchSegment& a, const SketchSegment& b) noexcept {
    const auto* x = std::get_if<PlanarLine>(&a);
    const auto* y = std::get_if<PlanarLine>(&b);
    if (x && y) {
        const auto   d = (*x)[1] - (*x)[0], e = (*y)[1] - (*y)[0];
        const double det = Cross(d, e);
        if (det == 0.) {
            return {};
        }
        return {{(*x)[0] + d * (Cross((*y)[0] - (*x)[0], e) / det)}, 1};
    }
    const auto* p = std::get_if<CircularArc>(&a);
    const auto* q = std::get_if<CircularArc>(&b);
    if (x && q) {
        return LineCircle(*x, *q);
    }
    if (y && p) {
        return LineCircle(*y, *p);
    }
    if (!p || !q) {
        return {};
    }
    const auto   v = q->center_ - p->center_;
    const double d = glm::length(v), r = p->radius_, s = q->radius_;
    if (!(d > 0. && d <= r + s && d >= std::abs(r - s) && std::isfinite(d))) {
        return {};
    }
    const auto   dir = v * (1. / d);
    const double t   = (d * d + r * r - s * s) / (2. * d);
    const auto   m   = p->center_ + dir * t,
               n     = UV(-dir.y, dir.x) * std::sqrt(std::max(0., r * r - t * t));
    return {
        {m + n, m - n},
        2
    };
}

/**
 * @brief Finds the smallest gap between bounded lines and arcs.
 * @param a First loop.
 * @param b Second loop.
 * @param tolerance Positive spatial slack for accepting support hits.
 * @return Gap or no value on unsupported input.
 */
std::optional<double> LoopDistance(
    std::span<const SketchSegment> a,
    std::span<const SketchSegment> b,
    double                         tolerance) noexcept {
    if (!(tolerance > 0. && std::isfinite(tolerance)) || a.empty() || b.empty() ||
        a.size() > 8192 || b.size() > 8192 - a.size()) {
        return {};
    }
    for (auto loop : {a, b}) {
        for (const auto& s : loop) {
            if (s.index() > 1 || !SegmentPoint(s, 0.) || !SegmentPoint(s, 1.)) {
                return {};
            }
        }
    }
    double best = std::numeric_limits<double>::infinity();
    for (const auto& x : a) {
        for (const auto& y : b) {
            const auto hits = SegmentCrossings(x, y);
            for (std::size_t i = 0; i < hits.count_; ++i) {
                const auto p  = hits.points_[i];
                const auto dx = SegmentDistance(x, p), dy = SegmentDistance(y, p);
                if (dx && dy && *dx <= tolerance && *dy <= tolerance) {
                    return 0.;
                }
            }
            best = std::min({best, From(x, y, tolerance), From(y, x, tolerance)});
        }
    }
    if (!std::isfinite(best)) {
        return {};
    }
    return best;
}

/**
 * @brief Classifies the first loop against the second by gap, coverage and parity.
 * @param a Probe loop.
 * @param b Reference loop.
 * @param tolerance Positive spatial slack.
 * @return Directed placement or no decision.
 */
std::optional<LoopRelation> LoopPlacement(
    std::span<const SketchSegment> a,
    std::span<const SketchSegment> b,
    double                         tolerance) {
    const auto gap = LoopDistance(a, b, tolerance);
    if (!gap) {
        return {};
    }
    if (*gap <= tolerance) {
        std::vector<UV> scratch;
        for (const auto& segment : a) {
            if (!Covered(segment, b, tolerance, scratch)) {
                return LoopRelation::CROSSING;
            }
        }
        return LoopRelation::COINCIDENT;
    }
    const auto inside = LoopHolds(b, *SegmentPoint(a.front(), 0.));
    if (!inside) {
        return {};
    }
    return *inside ? LoopRelation::INSIDE : LoopRelation::OUTSIDE;
}

/**
 * @brief Detects contacts other than expected neighboring endpoints.
 * @param loop Ordered line and arc loop.
 * @param tolerance Positive spatial slack.
 * @return Whether a nonjoint contact exists, absent for unsupported input.
 */
std::optional<bool> LoopCrossesItself(std::span<const SketchSegment> loop, double tolerance) {
    if (!(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    std::vector<PlanarLine> ends;
    ends.reserve(loop.size());
    for (const auto& segment : loop) {
        const auto start = SegmentPoint(segment, 0.), end = SegmentPoint(segment, 1.);
        if (segment.index() > 1 || !start || !end) {
            return {};
        }
        ends.push_back({*start, *end});
    }
    for (std::size_t i = 0; i < loop.size(); ++i) {
        for (std::size_t j = i + 1; j < loop.size(); ++j) {
            const bool next = j == i + 1, wrap = i == 0 && j + 1 == loop.size();
            const auto near    = [&](UV a, UV b) { return glm::distance(a, b) <= tolerance; };
            const auto crosses = [&](UV p) {
                return !(next && near(p, ends[i][1])) && !(wrap && near(p, ends[i][0])) &&
                       OnSegment(loop[i], p, tolerance) && OnSegment(loop[j], p, tolerance);
            };
            for (auto p : {ends[i][0], ends[i][1], ends[j][0], ends[j][1]}) {
                if (crosses(p)) {
                    return true;
                }
            }
            const auto shared = [&](UV p) { return near(p, ends[j][0]) || near(p, ends[j][1]); };
            std::optional<UV> join;
            if (next && shared(ends[i][1])) {
                join = ends[i][1];
            } else if (wrap && shared(ends[i][0])) {
                join = ends[i][0];
            }
            const auto candidates = Contacts(loop[i], loop[j], join, tolerance);
            for (std::size_t k = 0; k < candidates.count_; ++k) {
                if (crosses(candidates.points_[k])) {
                    return true;
                }
            }
        }
    }
    return false;
}

}
