/**
 * @file proximity.h
 * @brief Compares bounded lines, arcs and their supporting curves.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_PROXIMITY_H
#define TS_SOLID_SKETCH_PROXIMITY_H

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Stores the ordered support intersections including repeated tangent points.
 */
struct SupportHits {
    std::array<glm::dvec2, 2> points_{};
    std::size_t               count_ = 0;
};

/**
 * @brief Describes the directed placement of one loop relative to another.
 */
enum class LoopRelation {
    INSIDE,
    OUTSIDE,
    COINCIDENT,
    CROSSING
};

/**
 * @brief Measures point distance to a bounded line or circular arc.
 * @param segment Bounded primitive.
 * @param point Planar probe.
 * @return Finite distance, absent for unsupported curves.
 */
[[nodiscard]] std::optional<double> SegmentDistance(
    const SketchSegment& segment,
    glm::dvec2           point) noexcept;

/**
 * @brief Intersects infinite line or circle supports without trimming.
 * @param a First support.
 * @param b Second support.
 * @return Ordered intersections, empty for unsupported or coincident supports.
 */
[[nodiscard]] SupportHits SegmentCrossings(const SketchSegment& a, const SketchSegment& b) noexcept;

/**
 * @brief Finds the smallest gap between bounded lines and arcs.
 * @param a First loop.
 * @param b Second loop.
 * @param tolerance Positive spatial slack for accepting support hits.
 * @return Gap or no value on unsupported input.
 */
[[nodiscard]] std::optional<double> LoopDistance(
    std::span<const SketchSegment> a,
    std::span<const SketchSegment> b,
    double                         tolerance) noexcept;

/**
 * @brief Classifies the first loop against the second by gap, coverage and parity.
 * @param a Probe loop.
 * @param b Reference loop.
 * @param tolerance Positive spatial slack.
 * @return Directed placement or no decision.
 */
[[nodiscard]] std::optional<LoopRelation>
LoopPlacement(std::span<const SketchSegment> a, std::span<const SketchSegment> b, double tolerance);

/**
 * @brief Detects contacts other than expected neighboring endpoints.
 * @param loop Ordered line and arc loop.
 * @param tolerance Positive spatial slack.
 * @return Whether a nonjoint contact exists, absent for unsupported input.
 */
[[nodiscard]] std::optional<bool> LoopCrossesItself(
    std::span<const SketchSegment> loop,
    double                         tolerance);

}

#endif
