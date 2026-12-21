/**
 * @file segment-intersection.h
 * @brief Returns isolated or overlapping contacts on two spatial segments.
 * @details Adapted from NVIDIA USD BRep SmGeomUtility. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_SEGMENT_INTERSECTION_H
#define TS_SOLID_CURVE_SEGMENT_INTERSECTION_H

#include "segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Points on the first segment in discovery order.
 */
struct SegmentIntersection {
    /**
     * @brief Active length, zero for a miss and two for an overlap.
     */
    unsigned count_ = 0;

    /**
     * @brief The first count entries contain the accepted world points.
     */
    SpatialLine points_{};
};

/**
 * @brief Tests endpoints, then the closest pair of points on the clipped lines.
 * @param a First bounded segment.
 * @param b Second bounded segment.
 * @param tolerance Nonnegative distance band in model units.
 * @return Zero to two contact points, absent for invalid or unrepresentable input.
 */
[[nodiscard]] std::optional<SegmentIntersection>
IntersectSegments(const SpatialLine& a, const SpatialLine& b, double tolerance) noexcept;

}

#endif
