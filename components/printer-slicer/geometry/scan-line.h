/**
 * @file
 * @brief Declares interval operations and the polygon scan kernel.
 */

#ifndef PRINTER_SLICER_GEOMETRY_SCAN_LINE_H
#define PRINTER_SLICER_GEOMETRY_SCAN_LINE_H

#include "edge-index.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief A sorted set of disjoint scalar ranges, with low in x and high in y.
 */
using Intervals = std::vector<glm::dvec2>;

/**
 * @brief Appends the intervals cut from a finite line by a segment and its round ends.
 * @param a First segment endpoint relative to the scan origin.
 * @param b Second segment endpoint relative to the scan origin.
 * @param direction Unit direction along the scan.
 * @param domain Finite scan domain in millimeters.
 * @param radius Capsule radius in millimeters.
 * @param result Destination for the strip and endpoint chords.
 */
void AppendCapsuleIntervals(
    glm::dvec2 a,
    glm::dvec2 b,
    glm::dvec2 direction,
    glm::dvec2 domain,
    double     radius,
    Intervals& result);

/**
 * @brief Intersects two sorted sets of ranges.
 * @param a First set.
 * @param b Second set.
 * @return Ranges common to both sets.
 */
[[nodiscard]] Intervals Intersect(const Intervals& a, const Intervals& b);

/**
 * @brief Subtracts a sorted set of ranges from another.
 * @param a Source ranges.
 * @param b Ranges to remove.
 * @return Portions of a outside b.
 */
[[nodiscard]] Intervals Subtract(const Intervals& a, const Intervals& b);

/**
 * @brief Intersects a line with the interior of a layer section.
 * @param index Boundary hierarchy.
 * @param origin Point at parameter zero in local XY.
 * @param direction Unit direction along the line.
 * @return Interior line intervals in millimeters.
 */
[[nodiscard]] Intervals ScanInside(const EdgeIndex& index, glm::dvec2 origin, glm::dvec2 direction);

/**
 * @brief Clips a line to within a requested distance of section edges.
 * @param index Boundary hierarchy.
 * @param origin Point at parameter zero in local XY.
 * @param direction Unit direction along the line.
 * @param interval Finite interval along the line.
 * @param radius Clearance from the section edge in millimeters.
 * @return Sorted merged intervals inside the union of boundary capsules.
 */
[[nodiscard]] Intervals ScanCapsules(
    const EdgeIndex& index,
    glm::dvec2       origin,
    glm::dvec2       direction,
    glm::dvec2       interval,
    double           radius);

/**
 * @brief Computes the cross-section remaining after Euclidean erosion.
 * @param index Boundary hierarchy.
 * @param origin Point at parameter zero in local XY.
 * @param direction Unit direction along the line.
 * @param radius Required boundary clearance in millimeters.
 * @return Interior intervals that meet the clearance requirement.
 */
[[nodiscard]] Intervals
ScanEroded(const EdgeIndex& index, glm::dvec2 origin, glm::dvec2 direction, double radius);

}

#endif
