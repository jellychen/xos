/**
 * @file profile.h
 * @brief Evaluates planar profiles and bounds their support.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_PROFILE_H
#define TS_SOLID_SKETCH_PROFILE_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Returns the homogeneous Bezier spans of a single open segment.
 * @param segment Analytic or polynomial sketch primitive.
 * @return Control nets in travel order or no value for invalid input.
 */
[[nodiscard]] std::optional<std::vector<std::vector<glm::dvec3>>> SegmentSpans(
    const SketchSegment& segment);

/**
 * @brief Evaluates a segment with angle-linear arc parameters.
 * @param segment Planar primitive.
 * @param t Local parameter, normally in the unit interval.
 * @return Finite point or no value on invalid input.
 */
[[nodiscard]] std::optional<glm::dvec2> SegmentPoint(
    const SketchSegment& segment,
    double               t) noexcept;

/**
 * @brief Measures the support interval of a region along a unit vector.
 * @param outer Outer boundary without interior holes.
 * @param direction Unit direction.
 * @param epsilon Positive absolute target for curved spans.
 * @return Minimum and maximum, or no value if unresolved.
 */
[[nodiscard]] std::optional<glm::dvec2> RegionExtentAlong(
    std::span<const SketchSegment> outer,
    glm::dvec2                     direction,
    double                         epsilon) noexcept;

/**
 * @brief Classifies a point by ray parity, including chords across gaps.
 * @param loop Ordered sketch segments.
 * @param point Query in sketch space.
 * @return Interior parity or no decision on an unresolved boundary.
 */
[[nodiscard]] std::optional<bool> LoopHolds(
    std::span<const SketchSegment> loop,
    glm::dvec2                     point) noexcept;

}

#endif
