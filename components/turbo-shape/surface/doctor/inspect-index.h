/**
 * @file inspect-index.h
 * @brief Shares a complete surface inspection with edit queries on the same version.
 */

#ifndef TS_SURFACE_DOCTOR_INSPECT_INDEX_H
#define TS_SURFACE_DOCTOR_INSPECT_INDEX_H

#include "options.h"
#include "report.h"
#include "surface/algorithms/contact-index.h"

namespace XOS::TS::Surface::Doctor::Detail {

/**
 * @brief Checks contacts involving a known subset of moved faces against a prepared index.
 * @param mesh Candidate with fixed connectivity and the original face numbering.
 * @param index Inspected starting surface of this motion.
 * @param faces Sorted, distinct faces incident to the selected vertices.
 * @return False for unresolved changed polygons or newly invalid contacts.
 * @pre Coordinates outside the supplied patch are unchanged.
 */
[[nodiscard]] bool CheckMovedFaces(
    const Mesh&                          mesh,
    const Surface::Detail::ContactIndex& index,
    std::span<const Face>                faces);

/**
 * @brief Runs the full diagnostic pass and optionally retains its spatial index.
 * @param mesh Read-only surface during both inspection and subsequent queries.
 * @param options Validation thresholds in model units.
 * @param index Optional storage. Only a clean report permits queries on the returned index.
 * @param previous Optional contact index of a fully inspected source version.
 * @return All findings, including orientation and volume checks on closed solids.
 * @throws std::invalid_argument If a threshold is negative or nonfinite.
 */
[[nodiscard]] Report InspectWithIndex(
    const Mesh&                          mesh,
    const Options&                       options,
    Surface::Detail::ContactIndex*       index,
    const Surface::Detail::ContactIndex* previous = nullptr);

}

#endif
