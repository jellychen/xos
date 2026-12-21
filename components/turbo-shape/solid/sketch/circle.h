/**
 * @file circle.h
 * @brief Recognizes complete arc loops and measures planar chord geometry.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_CIRCLE_H
#define TS_SOLID_SKETCH_CIRCLE_H

#include "arc.h"

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Expresses a point in units of a positive horizontal chord.
 * @param point Planar point.
 * @param leading Leading X coordinate.
 * @param trailing Trailing X coordinate.
 * @return Normalized point or no result for an invalid chord.
 */
[[nodiscard]] std::optional<glm::dvec2>
ChordCoordinates(glm::dvec2 point, double leading, double trailing) noexcept;

/**
 * @brief Measures a positive turn between two radial directions.
 * @param center Common origin.
 * @param start First ray point.
 * @param end Second ray point.
 * @return Counterclockwise angle modulo one revolution or no result for a missing ray.
 */
[[nodiscard]] std::optional<double>
CounterclockwiseSweep(glm::dvec2 center, glm::dvec2 start, glm::dvec2 end) noexcept;

/**
 * @brief Compares the stored supports of two circles.
 * @param a First circle.
 * @param b Second circle.
 * @param tolerance Strict center and radius tolerance.
 * @return True if both errors fall below the tolerance.
 */
[[nodiscard]] bool
SameCircle(const SketchCircle& a, const SketchCircle& b, double tolerance) noexcept;

/**
 * @brief Places a note beside the rightmost point of a circle.
 * @param circle Supporting circle.
 * @param height Note height in model units.
 * @return Lower corner of the note.
 */
[[nodiscard]] glm::dvec2 NoteBeside(const SketchCircle& circle, double height) noexcept;

/**
 * @brief Recognizes one directed turn of contiguous arcs on exactly one stored circle.
 * @param loop Borrowed cyclic segment list.
 * @return Circle or no result for gaps, mixed supports or unresolved closure.
 */
[[nodiscard]] std::optional<SketchCircle> LoopCircle(std::span<const SketchSegment> loop) noexcept;

}

#endif
