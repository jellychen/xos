/**
 * @file polygon-guess.cc
 * @brief Selects control triangles for a bounded point solve.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "point-solve.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

namespace {
using Point = glm::dvec3;
using UV    = glm::dvec2;

/**
 * @brief Projects a point onto a closed segment.
 * @param start First segment end.
 * @param end Second segment end.
 * @param point Test position.
 * @return Clamped parameter and distance.
 */
UV Segment(Point start, Point end, Point point) noexcept {
    const auto   d      = end - start;
    const double square = glm::dot(d, d);
    const double t = square < 1.e-24 ? 0. : std::clamp(glm::dot(point - start, d) / square, 0., 1.);
    return {t, glm::distance(point, start + t * d)};
}

/**
 * @brief Computes the two local coordinates and distance in smgu_TrianglePointDistance order.
 * @param a Local origin.
 * @param b End of the first side.
 * @param c End of the second side.
 * @param point Test point.
 * @return Local U, V and distance including the singular two-segment branch.
 */
Point Triangle(Point a, Point b, Point c, Point point) noexcept {
    const Point  x = b - a, y = c - a, r = point - a;
    const double xx = glm::dot(x, x), xy = glm::dot(x, y), yy = glm::dot(y, y);
    const double det = xx * yy - xy * xy;
    const double dx = glm::dot(x, r), dy = glm::dot(y, r);
    const double u = dx * yy - dy * xy, v = xx * dy - xy * dx;
    if (det == 0. || std::abs(det) < std::abs(u) * 1.e-12 || std::abs(det) < std::abs(v) * 1.e-12) {
        const UV first = Segment(a, b, point), second = Segment(a, c, point);
        return {first.x, second.x, std::min(first.y, second.y)};
    }
    UV uv(u / det, v / det);
    if (uv.x <= 0. || uv.y <= 0.) {
        uv = glm::clamp(uv, 0., 1.);
    } else if (uv.x + uv.y > 1.) {
        uv.y = Segment(b, c, point).x;
        uv.x = 1. - uv.y;
    }
    return {uv, glm::distance(point, a + uv.x * x + uv.y * y)};
}

/**
 * @brief Evaluates the control station including endpoint conventions.
 * @param basis Knot sequence for one axis.
 * @param index Control station.
 * @return Greville parameter.
 */
double Greville(const Basis& basis, std::size_t index) noexcept {
    const auto knots = basis.Knots();
    if (!index) {
        return knots.front();
    }
    if (index >= basis.Count() - 1) {
        return knots.back();
    }
    double sum = 0.;
    for (const auto knot : knots.subspan(index + 1, basis.Degree())) {
        sum += knot;
    }
    return sum / basis.Degree();
}
}

/**
 * @brief Builds the regular open-net seed from both triangles of each control quad.
 * @param tensor Validated control net.
 * @param target Cartesian test point.
 * @return Interpolated Greville parameters of the nearest triangle.
 */
glm::dvec2 PolygonGuess(const Tensor& tensor, glm::dvec3 target) noexcept {
    const auto& [u, v] = tensor.basis_;
    const auto pole    = [&](std::size_t i, std::size_t j) {
        const auto& h = tensor.controls_[j * u.Count() + i];
        return Point(h) / h.w;
    };
    double                     best = std::numeric_limits<double>::max();
    std::array<std::size_t, 2> index{};
    UV                         local(0.);
    for (std::size_t i = 0; i + 1 < u.Count(); ++i) {
        for (std::size_t j = 0; j + 1 < v.Count(); ++j) {
            const auto   b = pole(i + 1, j), c = pole(i, j + 1);
            const auto   first    = Triangle(pole(i, j), b, c, target);
            const auto   second   = Triangle(pole(i + 1, j + 1), c, b, target);
            const double distance = std::min(first.z, second.z);
            if (distance < best) {
                best  = distance;
                index = {i, j};
                local = first.z <= second.z ? UV(first) : 1. - UV(second);
            }
        }
    }
    UV seed;
    for (int axis = 0; axis < 2; ++axis) {
        const auto& basis = tensor.basis_[axis];
        const auto  i     = index[axis];
        seed[axis]        = Greville(basis, i);
        if (local[axis] > 1.e-6 && i + 1 < basis.Count()) {
            seed[axis] += local[axis] * (Greville(basis, i + 1) - seed[axis]);
        }
    }
    return seed;
}
}
