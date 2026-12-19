/**
 * @file face-partition.h
 * @brief Stabilizes new polygonal sections without modifying their boundaries.
 */

#ifndef TS_SURFACE_ALGORITHMS_FACE_PARTITION_H
#define TS_SURFACE_ALGORITHMS_FACE_PARTITION_H

#include "surface/doctor/report.h"
#include "surface/mesh.h"

#include <functional>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Propagates optional external provenance from a parent face to its new child.
 */
using InheritFace = std::function<void(Face, Face)>;

/**
 * @brief Replaces unstable internal diagonals at reported contacts in a closed candidate.
 * @param mesh Unpublished result of clipping.
 * @param audit Complete inspection of this exact candidate.
 * @param firstFace Ignore earlier slots, including original side walls of a plane cut.
 * @param inherit Optional receiver of parent and child slots.
 * @return True only after a clean full inspection.
 */
[[nodiscard]] bool StabilizeClipping(
    Mesh&              mesh,
    Doctor::Report     audit,
    size_t             firstFace,
    const InheritFace& inherit = {});

/**
 * @brief Selects stable diagonals for a newly constructed section polygon.
 * @param mesh Surface under construction.
 * @param face Newly attached cap with an oriented boundary.
 * @param limit Altitude below which rounding the section to mesh precision dominates.
 * @return True when all required chords could be inserted.
 */
[[nodiscard]] bool PartitionCap(Mesh& mesh, Face face, double limit);

/**
 * @brief Subdivides concave polygons into a cage with no support edges.
 * @param mesh Unpublished checked mesh.
 * @param inherit Optional receiver of parent and child slots.
 * @return True when every polygon has a consistent partition.
 */
[[nodiscard]] bool PartitionCage(Mesh& mesh, const InheritFace& inherit = {});

}

#endif
