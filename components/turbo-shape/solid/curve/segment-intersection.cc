/**
 * @file segment-intersection.cc
 * @brief Resolves finite line contacts and preserves both ends of a common interval.
 * @details Adapted from NVIDIA USD BRep SmGeomUtility. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "segment-intersection.h"

#include "solid/datum/line.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Projects a point onto the unbounded line, collapsing a zero direction to its origin.
 * @param line Origin and displacement.
 * @param p World point.
 * @return Parameter in the input direction scale.
 */
double Project(const DatumLine& line, glm::dvec3 p) noexcept {
    const auto   d      = line.direction_;
    const double square = glm::dot(d, d);
    return square < 1.e-24 ? 0. : glm::dot(p - line.origin_, d) / square;
}

}

/**
 * @brief Keeps endpoint contacts in reference order, then refines isolated solutions.
 * @param a Segment carrying the returned points.
 * @param b Opposite segment.
 * @param tolerance Maximum gap.
 * @return Contact data, absent on nonfinite input or overflow.
 */
std::optional<SegmentIntersection>
IntersectSegments(const SpatialLine& a, const SpatialLine& b, double tolerance) noexcept {
    const DatumLine first{a[0], a[1] - a[0]}, second{b[0], b[1] - b[0]};
    if (!(tolerance >= 0. && std::isfinite(tolerance)) || !Detail::Finite(first.origin_) ||
        !Detail::Finite(second.origin_) ||
        !std::isfinite(glm::dot(first.direction_, first.direction_)) ||
        !std::isfinite(glm::dot(second.direction_, second.direction_))) {
        return {};
    }
    tolerance = std::max(tolerance, 1.e-12);
    SegmentIntersection result;
    const auto          test = [&](const DatumLine& line, glm::dvec3 point, bool onFirst) {
        const double t    = std::clamp(Project(line, point), 0., 1.);
        const auto   foot = line.origin_ + t * line.direction_;
        if (!(glm::distance(foot, point) <= tolerance)) {
            return;
        }
        const auto candidate = onFirst ? point : foot;
        for (unsigned i = 0; i < result.count_; ++i) {
            const auto delta = candidate - result.points_[i];
            if (glm::dot(delta, delta) < tolerance * tolerance) {
                return;
            }
        }
        if (result.count_ < 2) {
            result.points_[result.count_++] = candidate;
        }
    };
    test(first, b[0], false);
    test(first, b[1], false);
    test(second, a[0], true);
    test(second, a[1], true);
    if (result.count_ == 2) {
        return result;
    }

    const auto pair = LineLineClosest(first, second);
    if (!pair) {
        return result;
    }
    const double u       = std::clamp(pair->x, 0., 1.);
    auto         p       = first.origin_ + u * first.direction_;
    const double v       = u == pair->x ? pair->y : Project(second, p);
    const double clipped = std::clamp(v, 0., 1.);
    const auto   q       = second.origin_ + clipped * second.direction_;
    if (clipped != v) {
        p = first.origin_ + std::clamp(Project(first, q), 0., 1.) * first.direction_;
    }
    const double gap = glm::distance(p, q);
    if (gap > tolerance) {
        return result;
    }
    if (result.count_) {
        const double separation = glm::distance(p, result.points_[0]);
        if (separation > 2. * tolerance && separation < gap * 100.) {
            result.points_[1] = p;
            result.count_     = 2;
            return result;
        }
    }
    result.points_[0] = p;
    result.count_     = 1;
    return result;
}

}
