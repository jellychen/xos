/**
 * @file
 * @brief Measures exact minimum distances between planar segments.
 */

#ifndef PRINTER_SLICER_GEOMETRY_SEGMENT_DISTANCE_H
#define PRINTER_SLICER_GEOMETRY_SEGMENT_DISTANCE_H

#include "edge-index.h"

#include <algorithm>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Measures squared Euclidean distance from a point to a finite edge.
 * @param point Query point in millimeters.
 * @param a First segment endpoint.
 * @param b Second segment endpoint.
 * @return Squared distance, including a degenerate endpoint segment.
 */
inline double PointDistanceSquared(glm::dvec2 point, glm::dvec2 a, glm::dvec2 b) noexcept {
    const auto   direction     = b - a;
    const auto   offset        = point - a;
    const double squaredLength = glm::dot(direction, direction);
    const double t             = squaredLength > 0.0
                                     ? std::clamp(glm::dot(offset, direction) / squaredLength, 0.0, 1.0)
                                     : 0.0;
    const auto   delta         = offset - direction * t;
    return glm::dot(delta, delta);
}

/**
 * @brief Measures squared clearance between two closed planar segments.
 * @param a First endpoint of the first segment.
 * @param b Second endpoint of the first segment.
 * @param c First endpoint of the second segment.
 * @param d Second endpoint of the second segment.
 * @return Squared separation, or zero when the segments touch or intersect.
 */
inline double
SegmentDistanceSquared(glm::dvec2 a, glm::dvec2 b, glm::dvec2 c, glm::dvec2 d) noexcept {
    const auto   run         = b - a;
    const auto   other       = d - c;
    const auto   offset      = c - a;
    const double denominator = Cross(run, other);
    if (denominator != 0.0) {
        const double t = Cross(offset, other) / denominator;
        const double u = Cross(offset, run) / denominator;
        if (t >= 0.0 && t <= 1.0 && u >= 0.0 && u <= 1.0) {
            return 0.0;
        }
    }

    return std::min(
        {PointDistanceSquared(a, c, d),
         PointDistanceSquared(b, c, d),
         PointDistanceSquared(c, a, b),
         PointDistanceSquared(d, a, b)});
}

}

#endif
