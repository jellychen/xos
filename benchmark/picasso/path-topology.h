/**
 * @file path-topology.h
 * @brief Independent checks for repeated vertices, cubic loops and transverse crossings.
 */

#ifndef BENCHMARK_PICASSO_PATH_TOPOLOGY_H
#define BENCHMARK_PICASSO_PATH_TOPOLOGY_H

#include "components/picasso/geometry/path.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace XOS::Picasso::Benchmark::Topology {

/**
 * @brief Cubic controls in traversal order, including both endpoints.
 */
using Arc = std::array<Point, 4>;

/**
 * @brief Displacement between control points.
 * @param a Destination.
 * @param b Origin.
 * @return Vector from b to a.
 */
inline Point Subtract(Point a, Point b) noexcept {
    return {a.x_ - b.x_, a.y_ - b.y_};
}

/**
 * @brief Signed area of two vectors.
 * @param a First vector.
 * @param b Second vector.
 * @return Oriented area.
 */
inline double Area(Point a, Point b) noexcept {
    return a.x_ * b.y_ - a.y_ * b.x_;
}

/**
 * @brief Test for two distinct interior parameters mapping to a common point.
 * @param arc Cubic segment.
 * @return True for an interior double point, excluding an ordinary closed endpoint.
 */
inline bool Loop(const Arc& arc) noexcept {
    const auto u = Subtract(arc[1], arc[0]), v = Subtract(arc[2], arc[1]),
               w = Subtract(arc[3], arc[2]);
    const Point a{w.x_ - 2 * v.x_ + u.x_, w.y_ - 2 * v.y_ + u.y_};
    const Point b{3 * (v.x_ - u.x_), 3 * (v.y_ - u.y_)};
    const Point c{3 * u.x_, 3 * u.y_};
    const auto  d = Area(a, b);
    if (d == 0) {
        return false;
    }
    const auto sum     = Area(c, a) / d;
    const auto product = sum * sum - Area(b, c) / d;
    return sum > 0 && sum < 2 && product > 0 && product > sum - 1 && sum * sum > 4 * product;
}

/**
 * @brief Bracket one arc across the entire control strip of another.
 * @param a Arc defining the projection axis.
 * @param b Arc whose endpoints are classified.
 * @return Negative for separation, positive for a strict bracket, zero for uncertainty.
 */
inline int Bracket(const Arc& a, const Arc& b) noexcept {
    const auto chord   = Subtract(a.back(), a.front());
    const auto project = [&](Point p) {
        return (p.x_ == a.back().x_ && p.y_ == a.back().y_) ? 0.0
                                                            : Area(chord, Subtract(p, a.front()));
    };
    const auto [lo, hi] = std::minmax({0., project(a[1]), project(a[2])});
    const auto p = project(b[0]), q = project(b[3]);
    if (std::min(p, q) < lo && std::max(p, q) > hi) {
        return 1;
    }
    const auto u = project(b[1]), v = project(b[2]);
    if (std::min({p, q, u, v}) >= hi || std::max({p, q, u, v}) <= lo) {
        return -1;
    }
    return 0;
}

/**
 * @brief Search for a transverse interior intersection using independent convex hull brackets.
 * @param a First segment.
 * @param b Second segment.
 * @param depth Remaining subdivision depth.
 * @return True only when both arcs span each other's complete control strips.
 */
inline bool Crosses(const Arc& a, const Arc& b, int depth = 36) noexcept {
    const auto width = [](const Arc& s, double Point::* axis) {
        return std::minmax({s[0].*axis, s[1].*axis, s[2].*axis, s[3].*axis});
    };
    double x = 0, y = 0;
    for (auto axis : {&Point::x_, &Point::y_}) {
        const auto [p, q] = width(a, axis);
        const auto [u, v] = width(b, axis);
        if (q <= u || v <= p) {
            return false;
        }
        x = std::max(x, q - p);
        y = std::max(y, v - u);
    }
    const int first = Bracket(a, b);
    if (first < 0) {
        return false;
    }
    const int second = Bracket(b, a);
    if (second < 0 || (first && second) || depth == 0) {
        return first > 0 && second > 0;
    }
    const Arc& s     = x >= y ? a : b;
    const Arc& other = x >= y ? b : a;
    /*
     * An asymmetric split keeps common half-parameter contacts inside an interval.
     */
    const auto mid = [](Point a, Point b) {
        return Point{std::lerp(a.x_, b.x_, 0.46875), std::lerp(a.y_, b.y_, 0.46875)};
    };
    const auto p = mid(s[0], s[1]), q = mid(s[1], s[2]), r = mid(s[2], s[3]);
    const auto u = mid(p, q), v = mid(q, r), w = mid(u, v);
    return Crosses({s[0], p, u, w}, other, depth - 1) || Crosses({w, v, r, s[3]}, other, depth - 1);
}

/**
 * @brief Inspect one result, allowing separate closed contours to touch at shared endpoints.
 * @param path Filled result.
 * @return Empty on success. Crossings and loops take priority over repeated junctions.
 */
inline const char* Violation(const Path& path) {
    std::vector<Arc> edges;
    edges.reserve(path.Commands().size());
    bool       repeated = false;
    size_t     begin    = 0;
    Point      start{}, current{};
    const auto equal = [](Point a, Point b) { return a.x_ == b.x_ && a.y_ == b.y_; };
    for (const auto& command : path.Commands()) {
        if (command.verb_ == PathVerb::MOVE) {
            start = current = command.points_[0];
            begin           = edges.size();
            continue;
        }
        const auto end =
            command.verb_ == PathVerb::CLOSE ? start : command.points_[command.PointCount() - 1];
        if (!command.IsCurve() && equal(current, end)) {
            continue;
        }
        const auto controls = command.CubicPoints(current);
        const Arc  edge     = command.IsCurve() ? Arc{current, controls[0], controls[1], end}
                                                : Arc{current, current, end, end};
        if (command.verb_ == PathVerb::CUBIC && Loop(edge)) {
            return "loop";
        }
        for (size_t i = 0; i < edges.size(); ++i) {
            if (i >= begin && equal(edges[i][0], current)) {
                repeated = true;
            }
            if (Crosses(edge, edges[i])) {
                return "crossing";
            }
        }
        edges.push_back(edge);
        current = end;
    }
    return repeated ? "repeat" : "";
}

}

#endif
