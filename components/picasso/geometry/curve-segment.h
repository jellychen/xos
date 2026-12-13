/**
 * @file curve-segment.h
 * @brief Shared de Casteljau splitting and monotone partitioning for boolean operations.
 */

#ifndef XOS_PICASSO_GEOMETRY_CURVE_SEGMENT_H
#define XOS_PICASSO_GEOMETRY_CURVE_SEGMENT_H

#include "point.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace XOS::Picasso::Detail::Bezier {

/**
 * @brief One boundary segment from the original or clipped contour.
 */
struct Segment {
    /**
     * @brief Segment starting point.
     */
    Point start_;

    /**
     * @brief First cubic control, ignored for a line.
     */
    Point first_;

    /**
     * @brief Second cubic control, ignored for a line.
     */
    Point second_;

    /**
     * @brief Segment ending point.
     */
    Point end_;

    /**
     * @brief Whether the segment is a cubic Bézier.
     */
    bool cubic_;
};

/**
 * @brief Compares exact points in the common source coordinate system.
 * @param a First point.
 * @param b Second point.
 * @return Whether the two coordinates agree.
 */
[[nodiscard]] inline bool Equal(Point a, Point b) noexcept {
    return a.x_ == b.x_ && a.y_ == b.y_;
}

/**
 * @brief Reduce collinear Béziers for filled contours, including double-backs.
 * @param edge Original cubic.
 * @return True if the net winding contribution is exactly the endpoint chord.
 */
[[nodiscard]] inline bool IsStraight(const Segment& edge) noexcept {
    Point anchor = edge.end_;
    if (Equal(anchor, edge.start_)) {
        anchor = Equal(edge.start_, edge.first_) ? edge.second_ : edge.first_;
    }
    const double dx = anchor.x_ - edge.start_.x_, dy = anchor.y_ - edge.start_.y_;
    const auto   aligned = [&](Point p) {
        return dx * (p.y_ - edge.start_.y_) == dy * (p.x_ - edge.start_.x_);
    };
    return aligned(edge.first_) && aligned(edge.second_);
}

/**
 * @brief Detect a vanishing cubic coefficient before introducing rounding in subdivision.
 * @param edge Cubic represented by four control points.
 * @return True if both coordinates have degree at most two.
 */
[[nodiscard]] inline bool IsQuadratic(const Segment& edge) noexcept {
    const auto reduced = [](double a, double b, double c, double d) {
        return d - a == 3 * (c - b);
    };
    return reduced(edge.start_.x_, edge.first_.x_, edge.second_.x_, edge.end_.x_) &&
           reduced(edge.start_.y_, edge.first_.y_, edge.second_.y_, edge.end_.y_);
}

/**
 * @brief Interpolates two points in path units.
 * @param a Initial point.
 * @param b Final point.
 * @param t Parameter from zero to one.
 * @return Interpolated point.
 */
[[nodiscard]] inline Point Lerp(Point a, Point b, double t) noexcept {
    return {std::lerp(a.x_, b.x_, t), std::lerp(a.y_, b.y_, t)};
}

/**
 * @brief Splits a line or cubic without changing its traced curve.
 * @param segment Original segment.
 * @param t Split parameter in [0, 1].
 * @return Left and right segments parameterized independently.
 */
[[nodiscard]] inline std::pair<Segment, Segment> Split(const Segment& segment, double t) noexcept {
    if (!segment.cubic_) {
        const auto at = Lerp(segment.start_, segment.end_, t);
        return {
            {segment.start_, {}, {},           at, false},
            {            at, {}, {}, segment.end_, false}
        };
    }
    const auto a  = Lerp(segment.start_, segment.first_, t);
    const auto b  = Lerp(segment.first_, segment.second_, t);
    const auto c  = Lerp(segment.second_, segment.end_, t);
    const auto d  = Lerp(a, b, t);
    const auto e  = Lerp(b, c, t);
    const auto at = Lerp(d, e, t);
    return {
        {segment.start_, a, d,           at, true},
        {            at, e, c, segment.end_, true}
    };
}

/**
 * @brief Returns a cubic or line restricted to the requested parameter interval.
 * @param segment Original untrimmed segment.
 * @param begin Start parameter.
 * @param end End parameter, strictly greater than begin.
 * @return Subsegment with the original curve's endpoints at the new parameters.
 */
[[nodiscard]] inline Segment Trim(const Segment& segment, double begin, double end) noexcept {
    const auto first  = end == 1.0 ? segment : Split(segment, end).first;
    auto       result = begin == 0.0 ? first : Split(first, begin / end).second;
    /*
     * Adjacent fragments share endpoints evaluated from the same original
     * segment and parameter, regardless of how each fragment was trimmed.
     */
    if (begin != 0.0) {
        result.start_ = Split(segment, begin).first.end_;
    }
    return result;
}

/**
 * @brief Reads one coordinate of a point for the current half-plane.
 * @param point Source point.
 * @param horizontal Whether to use the x axis.
 * @return Coordinate along the chosen axis.
 */
[[nodiscard]] inline double Axis(Point point, bool horizontal) noexcept {
    return horizontal ? point.x_ : point.y_;
}

/**
 * @brief Inserts interior derivative roots to partition a cubic into monotone pieces.
 * @param segment Original cubic or line segment.
 * @param horizontal Whether to test the x or y axis.
 * @param parts Output array for the endpoints and up to two roots.
 * @return Number of distinct sorted parameters.
 */
[[nodiscard]] inline std::size_t
MonotoneParts(const Segment& segment, bool horizontal, std::array<double, 4>& parts) noexcept {
    parts[0]          = 0.0;
    std::size_t count = 1;
    if (segment.cubic_) {
        const double d0 = Axis(segment.first_, horizontal) - Axis(segment.start_, horizontal);
        const double d1 = Axis(segment.second_, horizontal) - Axis(segment.first_, horizontal);
        const double d2 = Axis(segment.end_, horizontal) - Axis(segment.second_, horizontal);
        const double a  = d0 - 2.0 * d1 + d2;
        const double b  = 2.0 * (d1 - d0);
        const double c  = d0;

        /**
         * @brief Retains finite roots strictly inside the original segment.
         * @details The parameter t is a candidate derivative root in curve space.
         */
        const auto add = [&](double t) {
            if (t > 0.0 && t < 1.0) {
                parts[count++] = t;
            }
        };
        if (a == 0.0) {
            if (b != 0.0) {
                add(-c / b);
            }
        } else {
            const double discriminant = std::fma(-4.0 * a, c, b * b);
            if (discriminant >= 0.0) {
                const double q = -0.5 * (b + std::copysign(std::sqrt(discriminant), b));
                if (q != 0.0) {
                    add(q / a);
                    add(c / q);
                }
            }
        }
    }
    parts[count++] = 1.0;
    std::sort(parts.begin(), parts.begin() + count);
    return static_cast<std::size_t>(
        std::unique(parts.begin(), parts.begin() + count) - parts.begin());
}

}

#endif
