/**
 * @file region-query.cc
 * @brief Classifies sketch regions and bounds their directional reach.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "region-query.h"

#include "area.h"
#include "profile.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace XOS::TS::Solid {
namespace {

using Point  = glm::dvec2;
using Bounds = glm::dvec2;

constexpr double kInfinity = std::numeric_limits<double>::infinity();

/**
 * @brief Widens each end after a single rounded operation.
 * @param lo Lower endpoint.
 * @param hi Upper endpoint.
 * @return Conservative bounds or the entire line for indeterminate arithmetic.
 */
Bounds Enclose(double lo, double hi) noexcept {
    if (!std::isfinite(lo) || !std::isfinite(hi)) {
        return {-kInfinity, kInfinity};
    }
    return {lo - (std::abs(lo) * 2.3e-16 + 1.e-300), hi + (std::abs(hi) * 2.3e-16 + 1.e-300)};
}

/**
 * @brief Multiplies enclosed scalars including intervals crossing zero.
 * @param a First factor.
 * @param b Second factor.
 * @return Outward rounded product.
 */
Bounds Product(Bounds a, Bounds b) noexcept {
    if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y)) {
        return {-kInfinity, kInfinity};
    }
    const auto [lo, hi] = std::minmax({a.x * b.x, a.x * b.y, a.y * b.x, a.y * b.y});
    return Enclose(lo, hi);
}

/**
 * @brief Adds enclosed scalars in evaluation order.
 * @param a First term.
 * @param b Second term.
 * @return Outward rounded sum.
 */
Bounds Sum(Bounds a, Bounds b) noexcept {
    return Enclose(a.x + b.x, a.y + b.y);
}

/**
 * @brief Evaluates support using a circle for each arc and the hull for positive weights.
 * @param loop Outer contour.
 * @param from Reference point.
 * @param dx Enclosed horizontal direction.
 * @param dy Enclosed vertical direction.
 * @return Minimum lower endpoint or no value if any bound fails.
 */
std::optional<double> Reach(ProfileLoop loop, Point from, Bounds dx, Bounds dy) noexcept {
    const auto project = [&](Point p) {
        const Point v = p - from;
        return Sum(Product(Enclose(v.x, v.x), dx), Product(Enclose(v.y, v.y), dy));
    };
    double     low    = kInfinity;
    const auto extend = [&](Bounds value) {
        low = std::min(low, value.x);
        return std::isfinite(value.x) && std::isfinite(value.y);
    };
    std::optional<Bounds> length;
    for (const auto& segment : loop) {
        if (const auto* arc = std::get_if<CircularArc>(&segment)) {
            if (!std::isfinite(arc->start_) || !std::isfinite(arc->sweep_) ||
                !std::isfinite(arc->radius_)) {
                return {};
            }
            if (!length) {
                const auto square = Sum(Product(dx, dx), Product(dy, dy));
                length            = Enclose(std::sqrt(std::max(square.x, 0.)), std::sqrt(square.y));
            }
            const auto center = project(arc->center_);
            const auto radius = Product(Bounds(std::abs(arc->radius_)), *length);
            if (!extend(Enclose(center.x - radius.y, center.y - radius.x))) {
                return {};
            }
            continue;
        }
        if (const auto* conic = std::get_if<ConicSegment>(&segment)) {
            if (!(conic->weight_ > 0. && std::isfinite(conic->weight_)) ||
                !extend(project(conic->start_)) || !extend(project(conic->apex_)) ||
                !extend(project(conic->end_))) {
                return {};
            }
            continue;
        }
        std::span<const Point> points;
        if (const auto* line = std::get_if<PlanarLine>(&segment)) {
            points = *line;
        } else if (const auto* cubic = std::get_if<PlanarCubic>(&segment)) {
            points = *cubic;
        } else if (const auto* controls = std::get_if<std::span<const Point>>(&segment)) {
            points = *controls;
        }
        if (points.empty() || points.size() > 10) {
            return {};
        }
        for (auto p : points) {
            if (!extend(project(p))) {
                return {};
            }
        }
    }
    return std::isfinite(low) ? std::optional(low) : std::nullopt;
}

}

/**
 * @brief Classifies a point against the outer loop and each hole.
 * @param region Borrowed sketch contours.
 * @param point Position in the sketch frame.
 * @return Location or no value for malformed input.
 */
std::optional<RegionPlace> ClassifyRegion(const ProfileRegion& region, glm::dvec2 point) noexcept {
    /*
     * Validate even an unreachable hole before returning an outside decision.
     */
    if (!std::isfinite(point.x) || !std::isfinite(point.y) || !LoopSignedArea(region.outer_)) {
        return {};
    }
    for (auto hole : region.holes_) {
        if (!LoopSignedArea(hole)) {
            return {};
        }
    }
    const auto outer = LoopHolds(region.outer_, point);
    if (!outer || !*outer) {
        return outer ? RegionPlace::OUTSIDE : RegionPlace::BOUNDARY;
    }
    for (auto hole : region.holes_) {
        const auto inside = LoopHolds(hole, point);
        if (!inside || *inside) {
            return inside ? RegionPlace::OUTSIDE : RegionPlace::BOUNDARY;
        }
    }
    return RegionPlace::INSIDE;
}

/**
 * @brief Bounds the minimum projection over the outer control hull and arc supports.
 * @param region Borrowed sketch contours.
 * @param from Reference point.
 * @param direction Sketch direction without normalization.
 * @return Outward rounded lower bound or no finite enclosure.
 */
std::optional<double>
RegionReachLower(const ProfileRegion& region, glm::dvec2 from, glm::dvec2 direction) noexcept {
    return Reach(region.outer_, from, Bounds(direction.x), Bounds(direction.y));
}

/**
 * @brief Projects a spatial direction onto sketch axes with interval dot products.
 * @param region Borrowed sketch contours.
 * @param from Reference point in the sketch.
 * @param plane Sketch axes in world space.
 * @param onto Spatial direction without normalization.
 * @return Outward rounded lower bound or no finite enclosure.
 */
std::optional<double> RegionReachLower(
    const ProfileRegion& region,
    glm::dvec2           from,
    const PlaneForm&     plane,
    glm::dvec3           onto) noexcept {
    const auto dot = [&](glm::dvec3 axis) {
        const auto p = axis * onto;
        return Sum(Sum(Enclose(p.x, p.x), Enclose(p.y, p.y)), Enclose(p.z, p.z));
    };
    return Reach(region.outer_, from, dot(plane.du_), dot(plane.dv_));
}

}
