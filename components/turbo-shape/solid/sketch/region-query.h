/**
 * @file region-query.h
 * @brief Queries planar profiles with holes and offsets their contours.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_REGION_QUERY_H
#define TS_SOLID_SKETCH_REGION_QUERY_H

#include "solid/curve/segment.h"

#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Ordered segments borrowing their backing storage.
 */
using ProfileLoop = std::span<const SketchSegment>;

/**
 * @brief Non-owning region valid for the lifetime of all loops and control points.
 */
struct ProfileRegion {
    /**
     * @brief Exterior boundary in sketch coordinates.
     */
    ProfileLoop outer_;
    /**
     * @brief Interior boundaries in the same frame.
     */
    std::span<const ProfileLoop> holes_{};
};

/**
 * @brief Location relative to the filled part of a sketch.
 */
enum class RegionPlace {
    /**
     * @brief In the material.
     */
    INSIDE,
    /**
     * @brief Outside the outer boundary or inside a hole.
     */
    OUTSIDE,
    /**
     * @brief On a contour within the parity test resolution.
     */
    BOUNDARY
};

/**
 * @brief Classifies a point against the outer loop and each hole.
 * @param region Borrowed sketch contours.
 * @param point Position in the sketch frame.
 * @return Location or no value for malformed input.
 */
[[nodiscard]] std::optional<RegionPlace> ClassifyRegion(
    const ProfileRegion& region,
    glm::dvec2           point) noexcept;

/**
 * @brief Bounds the minimum projection over the outer control hull and arc supports.
 * @param region Borrowed sketch contours.
 * @param from Reference point.
 * @param direction Sketch direction without normalization.
 * @return Outward rounded lower bound or no finite enclosure.
 */
[[nodiscard]] std::optional<double>
RegionReachLower(const ProfileRegion& region, glm::dvec2 from, glm::dvec2 direction) noexcept;

/**
 * @brief Projects a spatial direction onto sketch axes with interval dot products.
 * @param region Borrowed sketch contours.
 * @param from Reference point in the sketch.
 * @param plane Sketch axes in world space.
 * @param onto Spatial direction without normalization.
 * @return Outward rounded lower bound or no finite enclosure.
 */
[[nodiscard]] std::optional<double> RegionReachLower(
    const ProfileRegion& region,
    glm::dvec2           from,
    const PlaneForm&     plane,
    glm::dvec3           onto) noexcept;

/**
 * @brief Tests for shared area between rational profiles including holes.
 * @param a First profile with material on the left.
 * @param b Second profile in the same coordinates.
 * @param epsilon Positive distance resolution.
 * @return Shared area, separation or no value for ambiguous or unsupported input.
 */
[[nodiscard]] std::optional<bool>
RegionsOverlap(const ProfileRegion& a, const ProfileRegion& b, double epsilon);

/**
 * @brief Moves a line and tangent arc loop to the right with stable segment indices.
 * @param loop Ordered input segments.
 * @param distance Signed distance to the right.
 * @return Moved segments with empty collapsed slots or no value on failure.\n * @details A zero
 * offset retains any borrowed Bezier controls.
 */
[[nodiscard]] std::optional<std::vector<std::optional<SketchSegment>>> OffsetLoop(
    std::span<const SketchSegment> loop,
    double                         distance);

}

#endif
