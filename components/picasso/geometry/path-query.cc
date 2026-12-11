/**
 * @file path-query.cc
 * @brief Tight segment bounds and fixed-point fill and stroke hit testing.
 */

#include "path.h"
#include "flatten.h"
#include "path-bounds.h"
#include "path-operation.h"
#include "stroke.h"
#include "../core/failure.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <utility>

namespace XOS::Picasso {
namespace {

/**
 * @brief Maps a validated path coordinate onto the subpixel grid.
 * @param value Coordinate within the path domain.
 * @return Signed fixed-point coordinate with eight fractional bits.
 */
std::int64_t Fixed(double value) noexcept {
    return static_cast<std::int64_t>(std::nearbyint(value * 256.0));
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
 * @brief Counts half-open crossings of a horizontal ray using exact integer orientation.
 * @param point Point in local path coordinates.
 * @param rule Nonzero or even-odd fill convention.
 * @param tolerance Maximum curve deviation before quantization.
 * @return Whether the point belongs to the filled path or its boundary.
 */
bool Path::Contains(Point point, FillRule rule, double tolerance) const {
    constexpr double kLimit = 1048576;
    if (!(std::abs(point.x_) <= kLimit && std::abs(point.y_) <= kLimit)) {
        return false;
    }
    if (!(std::isfinite(tolerance) && tolerance >= 1.0 / 65536.0)) {
        Detail::Fail<std::invalid_argument>("Picasso cubic tolerance out of range");
    }
    using Vertex = std::pair<std::int64_t, std::int64_t>;

    /**
     * @brief Quantizes one local point for exact integer orientation.
     */
    const auto vertex    = [](Point p) -> Vertex { return {Fixed(p.x_), Fixed(p.y_)}; };
    const auto [x, y]    = vertex(point);
    std::int64_t winding = 0;

    /**
     * @brief Accumulates the signed ray crossing and reports an exact edge hit.
     */
    const auto crosses = [&](Vertex from, Vertex to) {
        const auto [x0, y0] = from;
        const auto [x1, y1] = to;
        if (from == to || y < std::min(y0, y1) || y > std::max(y0, y1)) {
            return false;
        }
        const auto side = (x1 - x0) * (y - y0) - (y1 - y0) * (x - x0);
        if (side == 0 && x >= std::min(x0, x1) && x <= std::max(x0, x1)) {
            return true;
        }
        winding += (y0 <= y && y < y1 && side > 0) - (y1 <= y && y < y0 && side < 0);
        return false;
    };
    if (std::ranges::none_of(
            commands_, [](const auto& command) { return command.verb_ == PathVerb::CUBIC; })) {
        /*
         * Polygon and boolean output contours already consist of straight edges.
         * Walk their retained command storage directly, including implicit closing edges.
         */
        Vertex origin{};
        Vertex previous{};
        for (const auto& command : commands_) {
            if (command.verb_ == PathVerb::MOVE) {
                if (crosses(previous, origin)) {
                    return true;
                }
                previous = origin = vertex(command.points_[0]);
            } else {
                const auto next =
                    command.verb_ == PathVerb::CLOSE ? origin : vertex(command.points_[0]);
                if (crosses(previous, next)) {
                    return true;
                }
                previous = next;
            }
        }
        if (crosses(previous, origin)) {
            return true;
        }
    } else {
        for (const auto& contour : Detail::FlattenPath(*this, tolerance)) {
            auto previous = vertex(contour.points_.back());
            for (const auto p : contour.points_) {
                const auto next = vertex(p);
                if (crosses(previous, next)) {
                    return true;
                }
                previous = next;
            }
        }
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
 * @param tolerance Curve subdivision tolerance.
 * @return Closed winding contours of the result.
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
