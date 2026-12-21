/**
 * @file polyline.cc
 * @brief Simplifies sampled model curves and queries variable-width planar strokes.
 * @details Adapted from SolidCore geom/polyline and segment_band and NVIDIA SmGeomUtility.
 * See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "points.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point = glm::dvec3;
using UV    = glm::dvec2;

/**
 * @brief Orders double distances like total_cmp, including signed zeros and NaNs.
 * @param value Scalar distance.
 * @return Unsigned monotone order key.
 */
std::uint64_t OrderKey(double value) noexcept {
    constexpr auto kSign = std::uint64_t{1} << 63;
    const auto     bits  = std::bit_cast<std::uint64_t>(value);
    return bits & kSign ? ~bits : bits ^ kSign;
}

/**
 * @brief Preserves the last farthest sample when the endpoints coincide.
 * @param points At least three ordered positions.
 * @return The protected interior index or zero for an open polyline.
 */
std::size_t LoopTurn(std::span<const Point> points) noexcept {
    if (points.front() != points.back()) {
        return 0;
    }
    std::size_t   turn    = 1;
    std::uint64_t largest = 0;
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
        const auto key = OrderKey(glm::distance(points[i], points.front()));
        if (key >= largest) {
            turn    = i;
            largest = key;
        }
    }
    return turn;
}

/**
 * @brief Splits a span at its farthest sample or stops at the first failed merge test.
 * @param points All input samples.
 * @param first Start index of the candidate chord.
 * @param last End index of the candidate chord.
 * @param tolerance Maximum allowed distance.
 * @param merge Stop as soon as merging would violate the distance bound.
 * @return Interior index or zero when the chord meets tolerance.
 */
std::size_t SplitIndex(
    std::span<const Point> points,
    std::size_t            first,
    std::size_t            last,
    double                 tolerance,
    bool                   merge) noexcept {
    const Point  a = points[first], direction = points[last] - a;
    const double square   = glm::dot(direction, direction);
    std::size_t  split    = 0;
    double       farthest = tolerance;
    for (std::size_t i = first + 1; i < last; ++i) {
        /*
         * Hoist the chord invariants of smgu_SegmentPointDistance. Keep
         * division before clamping and the original zero-length threshold.
         */
        const double t =
            square < 1.e-24 ? 0. : std::clamp(glm::dot(points[i] - a, direction) / square, 0., 1.);
        double distance = glm::distance(a + t * direction, points[i]);
        if (merge && !(distance <= tolerance)) {
            return i;
        }
        if (std::isnan(distance)) {
            distance = std::numeric_limits<double>::infinity();
        }
        if (distance > farthest) {
            split    = i;
            farthest = distance;
        }
    }
    return split;
}

}

/**
 * @brief Emits left-to-right Douglas-Peucker leaves with one pending merge candidate.
 * @param points Borrowed world samples, empty and short inputs accepted.
 * @param tolerance Chord tolerance. Nonpositive or NaN values skip the split pass.
 * @param minStep Minimum retained spacing, disabled when nonpositive.
 * @return Ordered original positions with the closed turn protected.
 */
std::vector<Point>
SimplifyPolyline(std::span<const Point> points, double tolerance, double minStep) {
    if (points.size() <= 2 || (!(tolerance > 0.) && !(minStep > 0.))) {
        return {points.begin(), points.end()};
    }
    const auto         turn = LoopTurn(points);
    std::vector<Point> result;
    result.reserve(std::min(points.size(), std::size_t{64}));
    result.push_back(points.front());

    /*
     * Processing a left span before its right sibling produces sorted
     * survivor indices directly. Keep one pending vertex for the lookahead.
     */
    std::size_t previous = 0, pending = 0;
    const auto  emit = [&](std::size_t next) {
        if (pending && !(pending != turn && minStep > 0. &&
                         glm::distance(points[pending], points[previous]) < minStep &&
                         !SplitIndex(points, previous, next, tolerance, true))) {
            result.push_back(points[pending]);
            previous = pending;
        }
        pending = next;
    };
    if (tolerance > 0.) {
        std::vector<std::size_t> ends;
        ends.reserve(32);
        ends.push_back(points.size() - 1);
        if (turn) {
            ends.push_back(turn);
        }
        std::size_t first = 0;
        while (!ends.empty()) {
            const auto last = ends.back();
            if (last > first + 1) {
                const auto split = SplitIndex(points, first, last, tolerance, false);
                if (split) {
                    ends.push_back(split);
                    continue;
                }
            }
            emit(last);
            first = last;
            ends.pop_back();
        }
    } else {
        for (std::size_t i = 1; i < points.size(); ++i) {
            emit(i);
        }
    }
    result.push_back(points.back());
    return result;
}

/**
 * @brief Minimizes the squared band gap across the two round caps and the varying span.
 * @param trace Segment to test.
 * @param axis Centerline endpoints.
 * @param radii Radii in the same order as the axis.
 * @return The deepest contact in squared gap or no value on invalid input or a miss.
 */
std::optional<UV> SegmentBandContact(
    const std::array<UV, 2>& trace,
    const std::array<UV, 2>& axis,
    UV                       radii) noexcept {
    const auto finite = [](UV v) { return std::isfinite(v.x) && std::isfinite(v.y); };
    if (!finite(trace[0]) || !finite(trace[1]) || !finite(axis[0]) || !finite(axis[1]) ||
        !finite(radii) || radii.x < 0. || radii.y < 0.) {
        return {};
    }
    const auto   delta = trace[1] - trace[0], vector = axis[1] - axis[0];
    const double square = glm::dot(vector, vector);
    const double at     = square > 0. ? glm::dot(trace[0] - axis[0], vector) / square : 0.;
    const double speed  = square > 0. ? glm::dot(delta, vector) / square : 0.;
    if (!std::isfinite(at) || !std::isfinite(speed)) {
        return {};
    }

    /*
     * The closest axis position is affine only between consecutive cuts.
     */
    std::array<double, 4> cuts{0., 0., 1., 1.};
    if (speed != 0.) {
        cuts[1] = std::clamp((0. - at) / speed, 0., 1.);
        cuts[2] = std::clamp((1. - at) / speed, 0., 1.);
        if (OrderKey(cuts[2]) < OrderKey(cuts[1])) {
            std::swap(cuts[1], cuts[2]);
        }
    }
    const auto sample = [&](double t) {
        const double s = std::clamp(at + t * speed, 0., 1.);
        return std::pair{
            trace[0] + delta * t - (axis[0] + vector * s), radii.x + (radii.y - radii.x) * s};
    };
    const auto gap = [](const auto& p) { return glm::dot(p.first, p.first) - p.second * p.second; };
    std::optional<UV> hit;
    double            best = 0.;
    for (std::size_t i = 1; i < cuts.size(); ++i) {
        const double a = cuts[i - 1], b = cuts[i];
        if (a == b) {
            continue;
        }
        const auto   left = sample(a), right = sample(b);
        const auto   step      = right.first - left.first;
        const double dr        = right.second - left.second;
        const double curvature = glm::dot(step, step) - dr * dr;
        double       t;
        if (curvature > 0.) {
            const double slope = glm::dot(left.first, step) - left.second * dr;
            t                  = a + (b - a) * std::clamp(-slope / curvature, 0., 1.);
        } else {
            t = gap(left) <= gap(right) ? a : b;
        }
        const double distance = gap(sample(t));
        if (distance <= 0. && (!hit || distance < best)) {
            best = distance;
            hit  = trace[0] + delta * t;
        }
    }
    return hit;
}

}
