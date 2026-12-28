/**
 * @file degeneracy.h
 * @brief Declares local polygon checks shared by inspection and recovery.
 */

#ifndef TS_SOUP_DOCTOR_DEGENERACY_H
#define TS_SOUP_DOCTOR_DEGENERACY_H

#include "polygon-map.h"

namespace XOS::TS::SoupDoctor::Detail {

/**
 * @brief Measures every physical face and optionally locates redundant strips.
 * @param soup Immutable source mesh.
 * @param map Successfully imported component scales, or null to measure raw rings.
 * @param options Absolute and relative length and area thresholds.
 * @param report Receives original edge and face selections without contact testing.
 * @param slivers Optional output for redundant faces with two supporting neighbors.
 * @return False on an invalid range, coordinate or index.
 */
[[nodiscard]] bool MeasureDegeneracies(
    const Soup&            soup,
    const PolygonMap*      map,
    const Options&         options,
    Report&                report,
    std::vector<uint32_t>* slivers = nullptr);

/**
 * @brief Snaps single-use polygon samples to adjacent shared vertices before a retry.
 * @param source Original validated layout and indices.
 * @param scan Sorted short sides and affected faces in original numbering.
 * @param options Fidelity limits, including protected source faces.
 * @param restored Private buffer, possibly containing reordered contour rings.
 * @return Count of redundant samples merged into measured vertices.
 */
[[nodiscard]] size_t
SnapSamples(const Soup& source, const Report& scan, const Options& options, Soup& restored);

}

#endif
