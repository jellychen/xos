/**
 * @file triangle-repair.h
 * @brief Declares the independent triangle patch repair operations.
 */

#ifndef TS_SOUP_DOCTOR_TRIANGLE_REPAIR_H
#define TS_SOUP_DOCTOR_TRIANGLE_REPAIR_H

#include "geometry.h"

namespace XOS::TS::SoupDoctor {

namespace Detail {

/**
 * @brief Creates a triangle-only input before any vertex splitting, winding repair or welding.
 * @param source Immutable original buffers.
 * @param triangles Receives position and triangle incidence buffers only.
 * @param owners Original polygon for every generated triangle.
 * @param ancestry Original physical corner and texture ranges.
 * @param details Records how many polygons were converted.
 * @return False for invalid indices or an incomplete decomposition.
 */
[[nodiscard]] bool Triangulate(
    const Soup&    source,
    Soup&          triangles,
    Ring&          owners,
    PolygonMap&    ancestry,
    RepairDetails& details);

/**
 * @brief Replaces a thin triangle and one planar neighbor without deleting any sample.
 * @param map Candidate with intact source charts.
 * @param thin Defective triangle with an opposite neighbor on its longest side.
 * @param neighbor Sound triangle on the other side of the diagonal.
 * @return True only after confirming a planar, oriented and nondegenerate replacement pair.
 */
[[nodiscard]] bool StabilizePair(PolygonMap& map, Polygon& thin, Polygon& neighbor);

/**
 * @brief Replaces thin triangles inside one planar source without changing its outline.
 * @param map Geometric thresholds and immutable vertex positions.
 * @param group Candidate triangles from a single input polygon.
 * @return Number of new diagonals or zero if no safe alternative was found.
 */
size_t StabilizeSource(const PolygonMap& map, std::span<Polygon> group);

/**
 * @brief Restores the checked physical diagonal after the two halves of a quad flip.
 * @param source Original polygon coordinates and indices.
 * @param map Triangle candidate with polygon ancestry rebound.
 * @return False when a flipped quad has no valid split.
 */
[[nodiscard]] bool RestoreDiagonals(const Soup& source, PolygonMap& map);

/**
 * @brief Splits only newly clipped patches into triangles while retaining corner provenance.
 * @param map Triangulated candidate with polygonal fragments from closure or intersection.
 * @return False for a patch without a complete checked split.
 */
[[nodiscard]] bool SplitFragments(PolygonMap& map);

/**
 * @brief Retains the component with the most incident triangles.
 * @param map Triangulated candidate.
 * @param details Receives discarded component count.
 */
void KeepLargest(PolygonMap& map, RepairDetails& details);

/**
 * @brief Advances each new boundary by scoring admissible triangle corners.
 * @param map Candidate with polygonal caps generated during closure.
 * @return False if any cap cannot be triangulated.
 */
[[nodiscard]] bool FillPatches(PolygonMap& map);

/**
 * @brief Excises contact regions, grows unsuccessful selections and refills resulting openings.
 * @param map Triangular candidate.
 * @param options Repair limits.
 * @param policy Enabled operations and component policy.
 * @param geometry Contact index replaced after each attempt.
 * @param details Counts removed triangles and repair iterations.
 * @return True if no further patch edits are needed. Separate shells may still require exterior
 * cuts.
 */
[[nodiscard]] bool RepairPatches(
    PolygonMap&     map,
    const Options&  options,
    const Pipeline& policy,
    Geometry&       geometry,
    RepairDetails&  details);

}

}

#endif
