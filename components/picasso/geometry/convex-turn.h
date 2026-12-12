/**
 * @file convex-turn.h
 * @brief Linear-time certification of a single convex contour.
 */
#ifndef XOS_PICASSO_GEOMETRY_CONVEX_TURN_H
#define XOS_PICASSO_GEOMETRY_CONVEX_TURN_H
#include "point.h"

#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Test that edge directions turn consistently and make exactly one revolution.
 * @param vertices Open vertex list with implicit closure.
 * @param strict Reject collinear neighbours when offsetting a feather.
 * @return Orientation sign, or zero for unsuitable polygons.
 */
[[nodiscard]] inline int ConvexTurn(std::span<const Point> vertices, bool strict) noexcept {
    if (vertices.size() < 3) {
        return 0;
    }
    auto previous  = vertices.back();
    auto current   = vertices.front();
    int  sign      = 0;
    int  crossings = 0;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto   next = i + 1 == vertices.size() ? vertices.front() : vertices[i + 1];
        const double ax = current.x_ - previous.x_, ay = current.y_ - previous.y_;
        const double bx = next.x_ - current.x_, by = next.y_ - current.y_;
        const double det = ax * by - ay * bx;
        if (det == 0) {
            if (strict || ax * bx + ay * by <= 0) {
                return 0;
            }
        } else {
            const int direction = det < 0 ? -1 : 1;
            if (sign != 0 && direction != sign) {
                return 0;
            }
            sign = direction;
        }
        /*
         * Monotone tangent rotation crosses the horizontal axis twice per turn.
         * Include positive horizontal edges in only one half of the circle.
         * A star may have identical local turns but crosses more than twice.
         */
        if ((ay > 0 || (ay == 0 && ax > 0)) != (by > 0 || (by == 0 && bx > 0))) {
            if (++crossings > 2) {
                return 0;
            }
        }
        previous = current;
        current  = next;
    }
    return crossings == 2 ? sign : 0;
}
}
#endif
