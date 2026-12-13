/**
 * @file path-query.cc
 * @brief Tight segment bounds and continuous fill and stroke hit testing.
 */

#include "path.h"
#include "curve-segment.h"
#include "path-bounds.h"
#include "path-operation.h"
#include "stroke.h"
#include "../core/failure.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace XOS::Picasso {
namespace {

/**
 * @brief Count crossings of a horizontal ray through a Bézier control polygon.
 * @param edge Controls and endpoints relative to the query.
 * @param winding Running signed crossing count.
 * @param depth Recursion depth, bounded by coordinate precision.
 * @return True when a curve crossing is within the horizontal boundary tolerance.
 */
template <size_t N>
bool CrossCurve(const std::array<Point, N>& edge, std::int64_t& winding, int depth) noexcept {
    static_assert(N == 3 || N == 4);
    const auto a = edge.front(), d = edge.back();
    double     left = a.x_, right = a.x_, top = a.y_, bottom = a.y_;
    for (size_t i = 1; i < N; ++i) {
        left   = std::min(left, edge[i].x_);
        right  = std::max(right, edge[i].x_);
        top    = std::min(top, edge[i].y_);
        bottom = std::max(bottom, edge[i].y_);
    }
    /*
     * Keep the original control bounds exact. Once a curve straddles the
     * query, subdivision must retain crossings within 1/4096 of its x
     * coordinate even after a child hull moves entirely to one side.
     */
    constexpr double kBoundary = 1.0 / 4096;
    const double     margin    = depth && top != bottom ? kBoundary : 0;
    if (top > 0 || bottom < 0 || right < -margin ||
        (depth == 0 && left == right && top == bottom)) {
        return false;
    }
    /*
     * On the positive side, any intermediate forward and backward
     * crossings cancel. Only the signs at the endpoints are needed.
     */
    if (left > margin) {
        winding += int(d.y_ > 0) - int(a.y_ > 0);
        return false;
    }
    /*
     * The endpoint sign change proves a crossing exists. A small hull
     * alone is insufficient near a local extremum that misses the ray.
     */
    if (left >= -margin && right <= margin && (a.y_ > 0) != (d.y_ > 0)) {
        return true;
    }
    if ((a.x_ == 0 && a.y_ == 0) || (d.x_ == 0 && d.y_ == 0) || depth >= 56) {
        return true;
    }
    /*
     * Split in query-relative coordinates to retain subpixel precision
     * even for paths with a large common translation.
     */
    const auto mid = [](Point p, Point q) {
        return Point{(p.x_ + q.x_) * 0.5, (p.y_ + q.y_) * 0.5};
    };
    const auto ab = mid(a, edge[1]), bc = mid(edge[1], edge[2]), abc = mid(ab, bc);
    if constexpr (N == 3) {
        return CrossCurve(std::array{a, ab, abc}, winding, depth + 1) ||
               CrossCurve(std::array{abc, bc, d}, winding, depth + 1);
    } else {
        const auto cd = mid(edge[2], d), bcd = mid(bc, cd), center = mid(abc, bcd);
        return CrossCurve(std::array{a, ab, abc, center}, winding, depth + 1) ||
               CrossCurve(std::array{center, bcd, cd, d}, winding, depth + 1);
    }
}
}

/**
 * @brief Includes all segment endpoints and interior curve extrema.
 * @return Tight local bounds of the drawn segments.
 */
std::optional<Rect> Path::Bounds() const noexcept {
    return Detail::PathBounds(*this);
}

/**
 * @brief Counts half-open crossings without quantizing geometry to a raster grid.
 * @param point Point in local path coordinates.
 * @param rule Nonzero or even-odd fill convention.
 * @param tolerance Legacy tolerance, validated independently of curve evaluation.
 * @return Whether the point belongs to the filled path or its boundary.
 */
bool Path::Contains(Point point, FillRule rule, double tolerance) const {
    rule                    = ResolveFillRule(rule);
    constexpr double kLimit = 1048576;
    if (!(std::abs(point.x_) <= kLimit && std::abs(point.y_) <= kLimit)) {
        return false;
    }
    if (!(std::isfinite(tolerance) && tolerance >= 1.0 / 65536.0)) {
        Detail::Fail<std::invalid_argument>("Picasso cubic tolerance out of range");
    }
    const auto   relative = [&](Point p) { return Point{p.x_ - point.x_, p.y_ - point.y_}; };
    std::int64_t winding  = 0;
    const auto   line     = [&](Point a, Point b) {
        if (Detail::Bezier::Equal(a, b) || point.y_ < std::min(a.y_, b.y_) ||
            point.y_ > std::max(a.y_, b.y_) || point.x_ > std::max(a.x_, b.x_)) {
            return false;
        }
        const auto   u = relative(a), v = relative(b);
        const double det = u.x_ * v.y_ - u.y_ * v.x_;
        if (det == 0 && point.x_ >= std::min(a.x_, b.x_)) {
            return true;
        }
        winding += (u.y_ <= 0 && v.y_ > 0 && det > 0) - (v.y_ <= 0 && u.y_ > 0 && det < 0);
        return false;
    };

    Point current{}, origin{};
    for (const auto& command : commands_) {
        if (command.IsCurve()) {
            const auto& [a, b, c] = command.points_;
            if (command.verb_ == PathVerb::QUADRATIC) {
                if (CrossCurve(
                        std::array{relative(current), relative(a), relative(b)}, winding, 0)) {
                    return true;
                }
                current = b;
            } else {
                if (CrossCurve(
                        std::array{relative(current), relative(a), relative(b), relative(c)},
                        winding,
                        0)) {
                    return true;
                }
                current = c;
            }
        } else if (command.verb_ == PathVerb::MOVE) {
            if (line(current, origin)) {
                return true;
            }
            current = origin = command.points_[0];
        } else {
            const auto end = command.verb_ == PathVerb::CLOSE ? origin : command.points_[0];
            if (line(current, end)) {
                return true;
            }
            current = end;
        }
    }
    if (line(current, origin)) {
        return true;
    }
    return rule == FillRule::WINDING ? winding != 0 : winding % 2 != 0;
}

/**
 * @brief Tests the same expanded stroke geometry used by drawing.
 * @param point Query in path units.
 * @param style Stroke construction parameters.
 * @param tolerance Curve subdivision tolerance.
 * @return Whether the expanded stroke contains the query.
 */
bool Path::ContainsStroke(Point point, const StrokeStyle& style, double tolerance) const {
    return StrokeOutline(*this, style, tolerance).Contains(point, FillRule::WINDING, tolerance);
}

/**
 * @brief Applies a set operation using independent fill rules for the operands.
 * @param other Second path.
 * @param operation Boolean operation.
 * @param rule Fill rule for this path.
 * @param otherRule Fill rule for the second path.
 * @param tolerance Legacy tolerance validated for compatibility.
 * @return Contours that retain the operation fill convention.
 */
Path Path::Combine(
    const Path&   other,
    PathOperation operation,
    FillRule      rule,
    FillRule      otherRule,
    double        tolerance) const {
    return CombinePaths(*this, other, operation, rule, otherRule, tolerance);
}

}
