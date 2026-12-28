/**
 * @file pipe-sweep.cc
 * @brief Transports perpendicular sections and attaches welded all-quad caps.
 * @details Adapted from SolidCore form_pipe and cad-geom. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "pipe-geometry.h"

#include "pipe-limits.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cmath>
#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec3;

/**
 * @brief Full revolution in radians.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/*
 * Range reduction and polynomial coefficients follow the fdlibm family used
 * by SolidCore's libm 0.2.16. Both components share one bounded reduction.
 *
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 * Developed at SunSoft, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 */

/**
 * @brief Computes the two radial coefficients of a section using a common quadrant reduction.
 * @param angle Radians no further than a full revolution from zero.
 * @return Cosine followed by sine in SolidCore evaluation order.
 */
glm::dvec2 Circle(double angle) noexcept {
    const auto top      = std::bit_cast<std::uint64_t>(std::abs(angle)) >> 32;
    const int  quadrant = int(top > 0x3fe921fb) + int(top > 0x4002d97c) + int(top > 0x400f6a7a) +
                         int(top > 0x4015fdbc);
    const int turns = angle < 0. ? -quadrant : quadrant;
    double    x = angle, tail = 0.;
    if (turns) {
        // Successive non-overlapping pieces of pi/2 keep axis-aligned samples stable.
        constexpr std::array kHigh{
            1.57079632673412561417, 6.07710050630396597660e-11, 2.02226624871116645580e-21};
        constexpr std::array kLow{
            6.07710050650619224932e-11, 2.02226624879595063154e-21, 8.47842766036889956997e-32};
        double remainder = angle;
        for (std::size_t i = 0; i < 3; ++i) {
            const double part = turns * kHigh[i], next = remainder - part;
            const double residual = turns * kLow[i] - ((remainder - next) - part);
            x                     = next - residual;
            tail                  = (next - x) - residual;
            remainder             = next;
            if (std::abs(x) > 1.e-5 || (i == 1 && std::abs(x) > 1.e-13)) {
                break;
            }
        }
    }
    const double square = x * x, fourth = square * square, cube = x * square;
    const double sineRest =
        8.33333333332248946124e-03 +
        square * (-1.98412698298579493134e-04 + square * 2.75573137070700676789e-06) +
        square * fourth * (-2.50507602534068634195e-08 + square * 1.58969099521155010221e-10);
    constexpr double kCubic = -1.66666666666666324348e-01;
    const double     sine   = turns
                                  ? x - ((square * (.5 * tail - cube * sineRest) - tail) - cube * kCubic)
                              : top < 0x3e500000 ? x
                                                 : x + cube * (kCubic + square * sineRest);
    const double     cosRest =
        square * (4.16666666666666019037e-02 +
                  square * (-1.38888888888741095749e-03 + square * 2.48015872894767294178e-05)) +
        fourth * fourth *
            (-2.75573143513906633035e-07 +
             square * (2.08757232129817482790e-09 - square * 1.13596475577881948265e-11));
    const double head = 1. - .5 * square;
    const double cosine =
        top < 0x3e46a09e ? 1.
                         : head + (((1. - head) - .5 * square) + (square * cosRest - x * tail));
    switch ((turns + 4) % 4) {
    case 1:  return {-sine, cosine};
    case 2:  return {-cosine, -sine};
    case 3:  return {sine, -cosine};
    default: return {cosine, sine};
    }
}

/*
 * The inverse tangent uses cad-geom's two-component reduction with
 * polynomial coefficients from the SunPro inverse tangent.
 *
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 * Developed at SunPro, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 */

/**
 * @brief Keeps the rounding error of one addition.
 * @param a First addend.
 * @param b Second addend.
 * @return Rounded sum and residual.
 */
glm::dvec2 Sum(double a, double b) noexcept {
    const auto total = a + b, recovered = total - a;
    return {total, (a - (total - recovered)) + (b - recovered)};
}

/**
 * @brief Divides two compensated values.
 * @param a Numerator with residual.
 * @param b Denominator with residual.
 * @return Rounded quotient and correction.
 */
glm::dvec2 Ratio(glm::dvec2 a, glm::dvec2 b) noexcept {
    const double q = a.x / b.x;
    return {q, (std::fma(-q, b.x, a.x) + (a.y - q * b.y)) / b.x};
}

/**
 * @brief Evaluates the inverse tangent of a first-octant ratio.
 * @param ratio Nonnegative value at most one with residual.
 * @return Angle and residual in radians.
 */
glm::dvec2 Octant(glm::dvec2 ratio) noexcept {
    constexpr std::array kSeries{
        0x1.555555555550dp-2,
        -0x1.999999998ebc4p-3,
        0x1.24924920083ffp-3,
        -0x1.c71c6fe231671p-4,
        0x1.745cdc54c206ep-4,
        -0x1.3b0f2af749a6dp-4,
        0x1.10d66a0d03d51p-4,
        -0x1.dde2d52defd9ap-5,
        0x1.97b4b24760debp-5,
        -0x1.2b4442c6a6c2fp-5,
        0x1.0ad3ae322da11p-6};
    glm::dvec2 base{0.};
    if (ratio.x >= .4375) {
        const bool half          = ratio.x < .6875;
        base                     = half ? glm::dvec2(0x1.dac670561bb4fp-2, 0x1.a2b7f222f65e2p-56)
                                        : glm::dvec2(std::numbers::pi / 4., 0x1.1a62633145c07p-55);
        const double scale       = half ? 2. : 1.;
        auto         denominator = Sum(scale, ratio.x);
        denominator.y += ratio.y;
        ratio = Ratio({scale * ratio.x - 1., scale * ratio.y}, denominator);
    }
    const double square = ratio.x * ratio.x, fourth = square * square;
    double       even = kSeries[10], odd = kSeries[9];
    for (int i = 8; i >= 0; i -= 2) {
        even = kSeries[i] + fourth * even;
        if (i) {
            odd = kSeries[i - 1] + fourth * odd;
        }
    }
    auto         result = Sum(base.x, ratio.x);
    const double tail   = -ratio.x * (square * even + fourth * odd);
    result.y += base.y + (tail + ratio.y / (1. + square));
    return result;
}

/**
 * @brief Recovers the signed closing twist with compensation before quadrant reconstruction.
 * @param y Oriented sine of the residual angle.
 * @param x Cosine of the residual angle.
 * @return Signed twist in radians.
 */
double ClosingTwist(double y, double x) noexcept {
    const double ax = std::abs(x), ay = std::abs(y);
    const auto   large = std::max(ax, ay), small = std::min(ax, ay);
    if (small == 0. || !std::isfinite(large) || std::ilogb(large) - std::ilogb(small) > 60) {
        return std::atan2(y, x);
    }
    const double scale = std::scalbn(1., std::clamp(-std::ilogb(large), -1022, 1023));
    auto         angle = Octant(Ratio({small * scale, 0.}, {large * scale, 0.}));
    if (ay > ax || x < 0.) {
        const double factor   = ay > ax ? .5 : 1.;
        const double sign     = ay > ax && x < 0. ? 1. : -1.;
        auto         combined = Sum(std::numbers::pi * factor, sign * angle.x);
        combined.y += 0x1.1a62633145c07p-53 * factor + sign * angle.y;
        angle = combined;
    }
    return std::copysign(angle.x + angle.y, y);
}

/**
 * @brief Orthonormal directions at one sample.
 */
struct Frame {
    /**
     * @brief Section reference and positive quarter-turn, followed by the path tangent.
     */
    Point u_, v_, tangent_;
};

/**
 * @brief Normalizes an evaluator vector by component division.
 * @param v Input and output direction.
 * @return False if shorter than the evaluator threshold or nonfinite.
 */
bool Normalize(Point& v) noexcept {
    const double length = glm::length(v);
    if (!(length > 1.e-9) || !std::isfinite(length)) {
        return false;
    }
    v /= length;
    return true;
}

/**
 * @brief Applies the minimum rotation and removes residual tangent displacement.
 * @param up Section direction, updated on success.
 * @param a Previous unit tangent.
 * @param b Next unit tangent.
 * @return False on reversal or a singular section.
 */
bool Transport(Point& up, Point a, Point b) noexcept {
    const double along = std::clamp(glm::dot(a, b), -1., 1.);
    if (along < -1. + 1.e-10) {
        return false;
    }
    const auto axis    = glm::cross(a, b);
    const auto tilt    = glm::cross(axis, up);
    const auto rotated = up + tilt + glm::cross(axis, tilt) / (1. + along);
    up                 = rotated - b * glm::dot(rotated, b);
    return Normalize(up);
}

/**
 * @brief Constructs transported frames and distributes any residual closing twist by length.
 * @param points Chain without the repeated closing sample.
 * @param closed Whether the final sample connects to the first.
 * @param frames Preallocated frame array parallel to points.
 * @return True for a finite, consistently oriented frame chain.
 */
bool Frames(PipeGeometry::Path points, bool closed, std::span<Frame> frames) {
    const auto n = points.size();
    Point      first{}, previous{};
    double     length = 0.;
    for (std::size_t i = 0; i < n - (closed ? 0 : 1); ++i) {
        auto direction = points[(i + 1) % n] - points[i];
        if (closed) {
            length += glm::length(direction);
        }
        if (!Normalize(direction)) {
            return false;
        }
        if (i == 0) {
            first = direction;
        } else {
            auto& tangent = frames[i].tangent_;
            tangent       = previous + direction;
            if (!Normalize(tangent)) {
                return false;
            }
        }
        previous = direction;
    }
    if (closed) {
        first = previous + first;
        if (!Normalize(first)) {
            return false;
        }
    } else {
        frames.back().tangent_ = previous;
    }
    frames.front().tangent_ = first;
    const Point axis        = std::abs(first.x) < .9 ? Point(1., 0., 0.) : Point(0., 1., 0.);
    auto        up          = glm::cross(first, axis);
    if (!Normalize(up) || !Normalize(up)) {
        return false;
    }
    previous = first;
    for (std::size_t i = 0; i < n; ++i) {
        const auto tangent = frames[i].tangent_;
        if (i && !Transport(up, previous, tangent)) {
            return false;
        }
        frames[i].u_ = up;
        frames[i].v_ = glm::cross(tangent, up);
        previous     = tangent;
    }
    if (closed) {
        if (!Transport(up, previous, first)) {
            return false;
        }
        const auto   initial = frames.front().u_;
        const double correction =
            ClosingTwist(glm::dot(first, glm::cross(up, initial)), glm::dot(up, initial));
        double walked = 0.;
        for (std::size_t i = 0; i < n; ++i) {
            if (i) {
                walked += glm::length(points[i] - points[i - 1]);
            }
            const double angle  = correction * walked / length;
            auto&        frame  = frames[i];
            const auto   radial = Circle(angle);
            frame.u_            = frame.u_ * radial.x + frame.v_ * radial.y;
            frame.v_            = glm::cross(frame.tangent_, frame.u_);
        }
    }
    return true;
}

/**
 * @brief Maps a square control lattice onto a disk and reuses the existing rim indices.
 * @param cage Accumulated tube controls.
 * @param center Section origin.
 * @param frame Oriented section axes.
 * @param radius Tube radius.
 * @param density Intervals per octant.
 * @param ring Ordered rim indices.
 * @param reverse Whether this cap closes the starting end.
 */
void Cap(
    CagePiece&                   cage,
    Point                        center,
    const Frame&                 frame,
    double                       radius,
    std::size_t                  density,
    std::span<const std::size_t> ring,
    bool                         reverse) {
    const auto                       n        = 2 * density;
    constexpr double                 kQuarter = std::numbers::pi / 4.;
    std::array<std::size_t, 25 * 25> grid;
    for (std::size_t j = 0; j <= n; ++j) {
        for (std::size_t i = 0; i <= n; ++i) {
            double     x = double(i) / double(density) - 1., y = double(j) / double(density) - 1.;
            const auto distance = std::max(std::abs(x), std::abs(y));
            if (distance > 0.) {
                x /= distance;
                y /= distance;
            }
            double angle;
            if (std::abs(x) >= std::abs(y)) {
                angle = x >= 0. ? kQuarter * y : std::numbers::pi - kQuarter * y;
            } else {
                angle = y >= 0. ? 2. * kQuarter - kQuarter * x : -2. * kQuarter + kQuarter * x;
            }
            auto& id = grid[j * (n + 1) + i];
            if (i == 0 || j == 0 || i == n || j == n) {
                const double turns = (angle < 0. ? angle + kTurn : angle) / kTurn;
                id = ring[std::size_t(std::round(turns * double(ring.size()))) % ring.size()];
            } else {
                id                = cage.points_.size();
                const auto radial = Circle(angle);
                cage.points_.push_back(
                    center + (frame.u_ * radial.x + frame.v_ * radial.y) * (radius * distance));
            }
        }
    }
    for (std::size_t j = 0; j < n; ++j) {
        for (std::size_t i = 0; i < n; ++i) {
            const auto a = j * (n + 1) + i;
            cage.faces_.push_back({grid[a], grid[a + 1], grid[a + n + 2], grid[a + n + 1]});
            if (reverse) {
                std::ranges::reverse(cage.faces_.back());
            }
        }
    }
}
}

/**
 * @brief Builds a control cage using transported circular sections and optional square-grid caps.
 * @param points Centerline samples, including the repeated endpoint of a closed path.
 * @param radius Tube radius in model units.
 * @param density Number of intervals per octant, one through twelve.
 * @param closed Whether to close the side strips across the final seam.
 * @param caps Whether to close each open terminal.
 * @return Control cage or no value on refusal. This does not certify an embedded solid.
 */
std::optional<SweptCage> PipeGeometry::Sweep(
    std::span<const glm::dvec3> points,
    double                      radius,
    std::size_t                 density,
    bool                        closed,
    std::array<bool, 2>         caps) {
    if (density < 1 || density > 12 || !(radius >= .05 && radius <= 5000.) || points.size() < 2 ||
        points.size() > 4096) {
        return {};
    }
    for (auto p : points) {
        if (!Detail::Finite(p) || glm::length(p) > 100000.) {
            return {};
        }
    }
    if (closed) {
        if (points.size() < 4 || glm::length(points.front() - points.back()) > Detail::kPipeJoin) {
            return {};
        }
        points = points.first(points.size() - 1);
        caps   = {false, false};
    }
    const auto sides = 8 * density, layers = points.size() - (closed ? 0 : 1);
    const auto capCount = std::size_t(caps[0]) + std::size_t(caps[1]);
    const auto controls = sides * points.size() + capCount * (2 * density - 1) * (2 * density - 1);
    const auto faces    = sides * layers + capCount * 4 * density * density;
    if (controls > Detail::kPipeControls || faces > Detail::kPipeFaces) {
        return {};
    }
    std::vector<Frame> frames(points.size());
    if (!Frames(points, closed, frames)) {
        return {};
    }

    SweptCage result;
    auto&     cage = result.cage_;
    cage.points_.reserve(controls);
    cage.faces_.reserve(faces);
    std::array<glm::dvec2, 96> circle;
    for (std::size_t j = 0; j < sides; ++j) {
        const double angle = kTurn * double(j) / double(sides);
        circle[j]          = Circle(angle);
    }
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& frame = frames[i];
        for (std::size_t j = 0; j < sides; ++j) {
            cage.points_.push_back(
                points[i] + (frame.u_ * circle[j].x + frame.v_ * circle[j].y) * radius);
        }
    }
    for (std::size_t i = 0; i < layers; ++i) {
        const auto a = i * sides, b = ((i + 1) % points.size()) * sides;
        for (std::size_t j = 0; j < sides; ++j) {
            const auto next = (j + 1) % sides;
            cage.faces_.push_back({a + j, a + next, b + next, b + j});
        }
    }
    for (unsigned end = 0; end < 2; ++end) {
        const auto i    = end ? points.size() - 1 : 0;
        auto&      ring = result.ends_[end];
        ring.reserve(sides);
        for (std::size_t j = 0; j < sides; ++j) {
            ring.push_back(i * sides + j);
        }
        result.tangents_[end] = frames[i].tangent_;
        if (caps[end]) {
            Cap(cage, points[i], frames[i], radius, density, ring, end == 0);
        }
    }
    return result;
}
}
