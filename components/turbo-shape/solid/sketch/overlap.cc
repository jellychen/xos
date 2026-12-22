/**
 * @file overlap.cc
 * @brief Tests shared area using rational hull bounds and chord capsules.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "region-query.h"

#include "profile.h"
#include "profile-spans.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point    = glm::dvec2;
using Span     = std::span<const glm::dvec3>;
using Boundary = std::vector<std::vector<glm::dvec3>>;
using Range    = std::pair<double, double>;
using Net      = Detail::ProfileNet;

constexpr unsigned    kDepth  = 40;
constexpr std::size_t kBudget = 1U << 18;

/**
 * @brief Encloses a reference span and retains a chord only after its flatness test.
 */
struct Piece {
    /**
     * @brief Lower and upper corners of the projected hull.
     */
    PlanarLine box_;
    /**
     * @brief Span endpoints for a resolved flat piece.
     */
    std::optional<PlanarLine> chord_;
};

/**
 * @brief Projects a positive homogeneous control point.
 * @param p Weighted point.
 * @return Cartesian coordinates.
 */
Point UV(glm::dvec3 p) noexcept {
    return Point(p) / p.z;
}

/**
 * @brief Forms the signed area of two directions.
 * @param a First vector.
 * @param b Second vector.
 * @return Oriented determinant.
 */
double Det(Point a, Point b) noexcept {
    return a.x * b.y - a.y * b.x;
}

/**
 * @brief Encloses a positive rational span and tests control distances to its chord.
 * @param net Homogeneous controls.
 * @param tolerance Allowed sag.
 * @return Hull box with a certified chord when available.
 */
Piece Read(Span net, double tolerance) noexcept {
    const auto   p = UV(net.front()), q = UV(net.back()), d = q - p;
    const double length = glm::dot(d, d);
    Piece        result{
               {p, p},
               PlanarLine{p, q}
    };
    for (auto h : net) {
        const auto x = UV(h), v = x - p;
        result.box_[0] = glm::min(result.box_[0], x);
        result.box_[1] = glm::max(result.box_[1], x);
        const double t = length > 0. ? std::clamp(glm::dot(v, d) / length, 0., 1.) : 0.;
        const auto   r = v - t * d;
        if (!(std::hypot(r.x, r.y) <= tolerance)) {
            result.chord_.reset();
        }
    }
    return result;
}

/**
 * @brief Tests for overlap of two axis aligned boxes with a margin.
 * @param a First bounds.
 * @param b Second bounds.
 * @param r Permitted gap.
 * @return True when both axes overlap within the margin.
 */
bool Meet(const PlanarLine& a, const PlanarLine& b, double r) noexcept {
    return a[0].x <= b[1].x + r && b[0].x <= a[1].x + r && a[0].y <= b[1].y + r &&
           b[0].y <= a[1].y + r;
}

/**
 * @brief Clips an affine parameter to a scalar band.
 * @param a Start value.
 * @param b Rate.
 * @param lo Lower limit.
 * @param hi Upper limit.
 * @return Parameter interval or reversed limits for an empty set.
 */
Range Band(double a, double b, double lo, double hi) noexcept {
    if (b == 0.) {
        constexpr double kInf = std::numeric_limits<double>::infinity();
        return a >= lo && a <= hi ? Range{-kInf, kInf} : Range{1., 0.};
    }
    const auto p = (lo - a) / b, q = (hi - a) / b;
    return std::minmax(p, q);
}

/**
 * @brief Clips a reference chord to an expanded hull box.
 * @param line Reference chord.
 * @param box Probe bounds.
 * @param r Expansion distance.
 * @return True when some part of the chord enters the box.
 */
bool Hits(const PlanarLine& line, const PlanarLine& box, double r) noexcept {
    const auto p = line[0], d = line[1] - p;
    const auto x = Band(p.x, d.x, box[0].x - r, box[1].x + r);
    const auto y = Band(p.y, d.y, box[0].y - r, box[1].y + r);
    return std::max({x.first, y.first, 0.}) <= std::min({x.second, y.second, 1.});
}

/**
 * @brief Clips a line against a segment capsule using two discs and a strip.
 * @param line Probe line.
 * @param edge Reference segment.
 * @param r Capsule radius.
 * @return Enclosed parameter interval clipped to the probe segment.
 */
Range Capsule(const PlanarLine& line, const PlanarLine& edge, double r) noexcept {
    const auto   s = line[0], d = line[1] - s, u = edge[1] - edge[0];
    const double dd = glm::dot(d, d), uu = glm::dot(u, u);
    Range        result{1., 0.};
    const auto   add = [&](double lo, double hi) {
        if (lo <= hi && lo <= 1. && hi >= 0.) {
            result.first  = std::min(result.first, lo);
            result.second = std::max(result.second, hi);
        }
    };
    for (auto center : edge) {
        const auto   f = s - center;
        const double b = glm::dot(f, d), c = glm::dot(f, f) - r * r;
        const double delta = b * b - dd * c;
        if (dd == 0.) {
            if (c <= 0.) {
                return {0., 1.};
            }
        } else if (delta >= 0.) {
            const double w = std::sqrt(delta);
            add((-b - w) / dd, (-b + w) / dd);
        }
    }
    if (uu > 0.) {
        const auto   f     = s - edge[0];
        const double width = r * std::sqrt(uu);
        const auto   x     = Band(glm::dot(f, u), glm::dot(d, u), 0., uu);
        const auto   y     = Band(Det(u, f), Det(u, d), -width, width);
        add(std::max(x.first, y.first), std::min(x.second, y.second));
    }
    return result;
}

/**
 * @brief Determines whether a union of capsules covers an entire probe chord.
 * @param ranges Parameter intervals reused across probes.
 * @return True for coverage without gaps.
 */
bool Covered(std::vector<Range>& ranges) {
    std::ranges::sort(ranges);
    double reach = 0.;
    for (const auto& [lo, hi] : ranges) {
        if (lo > reach) {
            break;
        }
        reach = std::max(reach, hi);
        if (reach >= 1.) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Evaluates even odd parity over the entire boundary.
 * @param region Profile with optional holes.
 * @param point Interior witness.
 * @return Parity or no value on a boundary.
 */
std::optional<bool> Holds(const ProfileRegion& region, Point point) noexcept {
    auto odd = LoopHolds(region.outer_, point);
    for (auto hole : region.holes_) {
        const auto inside = LoopHolds(hole, point);
        if (!odd || !inside) {
            return {};
        }
        *odd ^= *inside;
    }
    return odd;
}

/**
 * @brief Evaluates a midpoint in the original interpolation order.
 * @param net Rational controls.
 * @return Cartesian midpoint.
 */
Point Middle(Span net) noexcept {
    Net work;
    std::ranges::copy(net, work.begin());
    for (auto n = net.size(); n > 1; --n) {
        for (std::size_t i = 1; i < n; ++i) {
            work[i - 1] += (work[i] - work[i - 1]) * .5;
        }
    }
    return UV(work.front());
}

/**
 * @brief Follows reference subdivision until a chord is flat or a depth limit is reached.
 * @param net Rational controls.
 * @param depth Remaining levels.
 * @param tolerance Maximum sag.
 * @param pieces Collected reference bounds.
 * @return False when the bounded workspace is exhausted.
 */
bool Flatten(Span net, unsigned depth, double tolerance, std::vector<Piece>& pieces) {
    const auto piece = Read(net, tolerance);
    if (piece.chord_ || !depth) {
        if (pieces.size() >= kBudget) {
            return false;
        }
        pieces.push_back(piece);
        return true;
    }
    Net left, right;
    Detail::SplitSpan(net, left, right);
    return Flatten(Span(right).first(net.size()), depth - 1, tolerance, pieces) &&
           Flatten(Span(left).first(net.size()), depth - 1, tolerance, pieces);
}

/**
 * @brief Merges neighbouring near chords while checking all intermediate corners.
 * @param lines Chords compacted in boundary order.
 * @param eps Maximum distance to the combined chord.
 */
void Merge(std::vector<PlanarLine>& lines, double eps) {
    std::size_t        count = 0;
    std::vector<Point> run;
    for (const auto& line : lines) {
        const auto a = line[0], b = line[1];
        if (count && lines[count - 1][1] == a) {
            const auto   first = lines[count - 1][0], delta = b - first;
            const double dd = glm::dot(delta, delta);
            run.push_back(a);
            if (std::ranges::all_of(run, [&](Point p) {
                    const auto   v = p - first;
                    const double t = dd > 0. ? std::clamp(glm::dot(v, delta) / dd, 0., 1.) : 0.;
                    const auto   r = v - delta * t;
                    return std::hypot(r.x, r.y) <= eps;
                })) {
                lines[count - 1][1] = b;
                continue;
            }
        }
        run.clear();
        lines[count++] = line;
    }
    lines.resize(count);
}

/**
 * @brief Looks for material on one side while saving near chords in boundary order.
 * @param source Spans to classify.
 * @param other Reference region.
 * @param boundary Reference spans.
 * @param eps Distance resolution.
 * @param near Chords awaiting an inward witness.
 * @return True on an interior witness, false if none, empty if undecided.
 */
std::optional<bool> Against(
    const Boundary&          source,
    const ProfileRegion&     other,
    const Boundary&          boundary,
    double                   eps,
    std::vector<PlanarLine>& near) {
    std::vector<Piece> pieces;
    pieces.reserve(boundary.size());
    for (const auto& span : boundary) {
        if (!Flatten(span, kDepth, .25 * eps, pieces)) {
            return {};
        }
    }

    std::size_t        remaining = kBudget;
    std::vector<Range> intervals;
    const auto test = [&](const auto& self, Span net, unsigned depth) -> std::optional<bool> {
        if (!remaining) {
            return {};
        }
        --remaining;
        const auto  piece = Read(net, .25 * eps);
        const auto& box   = piece.box_;
        bool        meets = false;
        intervals.clear();
        for (const auto& candidate : pieces) {
            if (!Meet(box, candidate.box_, eps)) {
                continue;
            }
            meets |= !candidate.chord_ || Hits(*candidate.chord_, box, 1.5 * eps);
            if (piece.chord_ && candidate.chord_ && Meet(box, candidate.box_, .5 * eps)) {
                const auto range = Capsule(*piece.chord_, *candidate.chord_, .5 * eps);
                if (range.first <= range.second) {
                    intervals.push_back(range);
                }
            }
        }
        if (!meets) {
            return Holds(other, Middle(net));
        }
        const auto extent = box[1] - box[0];
        if (!depth || std::max(extent.x, extent.y) <= eps || Covered(intervals)) {
            near.push_back({UV(net.front()), UV(net.back())});
            return false;
        }
        Net left, right;
        Detail::SplitSpan(net, left, right);
        const auto found = self(self, Span(left).first(net.size()), depth - 1);
        return !found || *found ? found : self(self, Span(right).first(net.size()), depth - 1);
    };
    for (const auto& span : source) {
        const auto found = test(test, span, kDepth);
        if (!found || *found) {
            return found;
        }
    }
    Merge(near, eps);
    return false;
}

/**
 * @brief Probes two resolutions left of a shared run with similar travel directions.
 * @param a First oriented chord.
 * @param b Second oriented chord.
 * @param eps Distance resolution.
 * @return Witness position or no value for an end contact or reversed run.
 */
std::optional<Point> Witness(const PlanarLine& a, const PlanarLine& b, double eps) noexcept {
    const auto box = [](const PlanarLine& line) {
        return PlanarLine{glm::min(line[0], line[1]), glm::max(line[0], line[1])};
    };
    if (!Meet(box(a), box(b), eps)) {
        return {};
    }
    const auto   da = a[1] - a[0], db = b[1] - b[0];
    const double la = glm::length(da), lb = glm::length(db);
    if (!(la > 0. && lb > 0. && glm::dot(da, db) > .5 * la * lb)) {
        return {};
    }
    const auto   u = da / la;
    const double x = glm::dot(b[0] - a[0], u), y = glm::dot(b[1] - a[0], u);
    const double lo = std::max(0., std::min(x, y)), hi = std::min(la, std::max(x, y));
    if (hi - lo <= .25 * std::min(la, lb)) {
        return {};
    }
    return a[0] + u * (.5 * (lo + hi)) + Point(-u.y, u.x) * 2. * eps;
}

}

/**
 * @brief Tests for shared area between rational profiles including holes.
 * @param a First profile with material on the left.
 * @param b Second profile in the same coordinates.
 * @param epsilon Positive distance resolution.
 * @return Shared area, separation or no value for ambiguous or unsupported input.
 */
std::optional<bool> RegionsOverlap(const ProfileRegion& a, const ProfileRegion& b, double epsilon) {
    if (!(epsilon > 0. && std::isfinite(epsilon))) {
        return {};
    }
    const auto read = [](const ProfileRegion& region, Boundary& spans) {
        return Detail::AppendSpans(region.outer_, spans) &&
               std::ranges::all_of(
                   region.holes_, [&](auto hole) { return Detail::AppendSpans(hole, spans); });
    };
    Boundary first, second;
    if (!read(a, first) || !read(b, second)) {
        return {};
    }
    std::vector<PlanarLine> left, right;
    const auto              ab = Against(first, b, second, epsilon, left);
    if (!ab || *ab) {
        return ab;
    }
    const auto ba = Against(second, a, first, epsilon, right);
    if (!ba || *ba) {
        return ba;
    }

    /*
     * A shared boundary alone could separate two solids. Require a witness
     * on the material side of both, retaining uncertainty on narrow runs.
     */
    std::optional<bool> answer = false;
    for (const auto& p : left) {
        for (const auto& q : right) {
            if (const auto at = Witness(p, q, epsilon)) {
                if (Holds(a, *at) == true && Holds(b, *at) == true) {
                    return true;
                }
                answer.reset();
            }
        }
    }
    return answer;
}

}
