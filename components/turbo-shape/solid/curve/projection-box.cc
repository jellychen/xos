/**
 * @file projection-box.cc
 * @brief Computes the oriented distance bound for a single Bezier leaf.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "projection-box.h"

#include "curve-values.h"
#include "solid/query/box-frame.h"
#include "solid/query/vector-angle.h"

#include <numbers>

namespace XOS::TS::Solid::Detail {

namespace {
using Box::Determinant;
using Box::Frame;
using Box::Point;
using Box::Unit;

/**
 * @brief Selects the largest sampled triangle and uses its longer incident side first.
 * @param points Cartesian Bezier controls.
 * @return Axes for the oriented box.
 */
Frame CurveAxes(std::span<const Point> points) noexcept {
    const auto  n = std::min<std::size_t>(7, points.size()), step = points.size() / n;
    std::size_t a = 0, b = n == 2 ? 0 : 1, c = n - 1;
    if (n > 3) {
        a           = 1;
        b           = 2;
        c           = 3;
        double best = 0.;
        for (std::size_t i = 0; i + 2 < n; ++i) {
            for (std::size_t j = i + 1; j + 1 < n; ++j) {
                const auto u = points[j * step] - points[i * step];
                for (std::size_t k = j + 1; k < n; ++k) {
                    const auto   cross = glm::cross(u, points[k * step] - points[i * step]);
                    const double area  = glm::dot(cross, cross) / 4.;
                    if (area > best) {
                        best = area;
                        a    = i;
                        b    = j;
                        c    = k;
                    }
                }
            }
        }
    }
    const auto u = points[b * step] - points[a * step], v = points[c * step] - points[a * step];
    return glm::dot(v, v) > glm::dot(u, u) ? Box::MakeFrame(v, u) : Box::MakeFrame(u, v);
}

/**
 * @brief Measures the target distance to the violating face, edge or corner.
 * @param axes Unit control frame.
 * @param low Local minimum.
 * @param high Local maximum.
 * @param target Test point.
 * @return Distance used by the leaf pruning test.
 */
double PlaneDistance(const Frame& axes, Point low, Point high, Point target) noexcept {
    const auto& [x, y, z] = axes;
    const auto  origin = x * low.x + y * low.y + z * low.z, width = high - low;
    const Frame edges{x * width.x, y * width.y, z * width.z};
    Frame       points, normals;
    unsigned    count    = 0;
    double      residual = 0.;
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
        const auto     normal = Unit(glm::cross(axes[j], axes[k]));
        const auto     start  = origin + .5 * (edges[j] + edges[k]);
        for (unsigned side = 0; side < 2; ++side) {
            const auto   p = side ? start + edges[i] : start, n = side ? normal : -normal;
            const double distance = glm::dot(n, target) - glm::dot(p, n);
            if (distance > 1.e-12) {
                if (count == 3) {
                    return 0.;
                }
                points[count]    = p;
                normals[count++] = n;
                residual         = distance;
            }
        }
    }
    if (count < 2) {
        return residual;
    }
    if (count == 2) {
        points[2]       = (points[0] + points[1]) / 2.;
        const auto axis = glm::cross(normals[0], normals[1]);
        if (glm::dot(axis, axis) < 1.e-24) {
            return 0.;
        }
        normals[2] = Unit(axis);
    }
    const auto& [a, b, c] = normals;
    const auto det        = Determinant(a, b, c);
    if (std::abs(det) < 1.e-12) {
        return 0.;
    }
    Point hit =
        (glm::dot(points[0], a) * glm::cross(b, c) + glm::dot(points[1], b) * glm::cross(c, a) +
         glm::dot(points[2], c) * glm::cross(a, b)) /
        det;
    if (count == 2) {
        hit += (glm::dot(target - hit, c) / glm::dot(c, c)) * c;
    }
    return glm::distance(hit, target);
}

/**
 * @brief Checks four evenly spaced positions and tangent directions on a Bezier leaf.
 * @param poles Homogeneous leaf polygon.
 * @param range Native span.
 * @param start Cartesian first control.
 * @param end Cartesian last control.
 * @return True when the line enclosure uses only the two endpoints.
 */
bool IsLine(std::span<const glm::dvec4> poles, glm::dvec2 range, Point start, Point end) noexcept {
    const auto   axis = end - start;
    const double tol =
        1.e-12 * (1. + std::max({std::abs(start.x), std::abs(start.y), std::abs(start.z)}));
    if (glm::dot(axis, axis) < tol * tol) {
        return false;
    }
    const unsigned         degree = unsigned(poles.size() - 1);
    std::array<double, 34> knots;
    std::fill_n(knots.begin(), degree + 1, range.x);
    std::fill_n(knots.begin() + degree + 1, degree + 1, range.y);
    Point previous = start;
    for (unsigned i = 1; i <= 3; ++i) {
        const double t = i == 3 ? range.y : range.x + double(i) / 3. * (range.y - range.x);
        std::array<std::array<double, 17>, 3> rows;
        if (!FillKnotRows<true, false>(knots, int(degree), degree, t, rows)) {
            return false;
        }
        const auto jet = ReduceCurve<1, Point>(rows, poles.data(), degree, true);
        if (!jet) {
            return false;
        }
        const auto error = ((*jet)[0] - previous) - axis / 3., tangent = (*jet)[1];
        if (glm::dot(error, error) > tol * tol || glm::dot(tangent, tangent) <= 1.e-24) {
            return false;
        }
        const double angle = VectorAngle(tangent, axis);
        if (std::min(angle, std::numbers::pi - angle) >= std::numbers::pi / 180.) {
            return false;
        }
        previous = (*jet)[0];
    }
    return true;
}
}

/**
 * @brief Builds both leaf enclosures and keeps just the query-dependent oriented bound.
 * @param poles Homogeneous Bezier controls.
 * @param range Native interval.
 * @param target Test point in model coordinates.
 * @return World bounds and distance to the oriented box.
 */
ProjectionBox
BoundProjection(std::span<const glm::dvec4> poles, glm::dvec2 range, Point target) noexcept {
    std::array<Point, 17> data;
    auto                  polygon = std::span(data).first(poles.size());
    const auto            project = [](glm::dvec4 h) { return Point(h) / h.w; };
    std::transform(poles.begin(), poles.end(), polygon.begin(), project);
    const auto axes = CurveAxes(polygon);
    const auto last = polygon.back();
    if (IsLine(poles, range, polygon.front(), last)) {
        polygon    = std::span(data).first(2);
        polygon[1] = last;
    } else if (poles.size() == 3 || poles.size() == 4) {
        const auto left  = (poles[0] + poles[1]) / 2.,
                   right = (poles[poles.size() - 2] + poles.back()) / 2.;
        polygon          = std::span(data).first(poles.size() * 2 - 2);
        polygon[1]       = project(left);
        if (poles.size() == 4) {
            const auto center = (poles[1] + poles[2]) / 2.;
            polygon[2]        = project((left + center) / 2.);
            polygon[3]        = project((center + right) / 2.);
        }
        polygon[polygon.size() - 2] = project(right);
        polygon.back()              = last;
    }
    Point low = polygon.front(), high = low, a, b;
    for (const auto& p : polygon.subspan(1)) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    Box::Bounds(polygon, axes, a, b);
    return {low, high, PlaneDistance(axes, a, b, target)};
}
}
