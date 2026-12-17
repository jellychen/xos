/**
 * @file repair.h
 * @brief Internal operations on private repair candidates.
 */

#ifndef TS_SURFACE_DOCTOR_REPAIR_H
#define TS_SURFACE_DOCTOR_REPAIR_H

#include "doctor.h"
#include "shells.h"

namespace XOS::TS::Surface::Doctor::Detail {

/**
 * @brief Rebuilds retained face loops with merged endpoints and optional reversed shells.
 * @param mesh Source version retained for property lookups.
 * @param report Current defect selections.
 * @param options Seam matching distance and repair limits.
 * @return Independent candidate or null when the source cannot be reconstructed safely.
 */
[[nodiscard]] std::shared_ptr<Mesh>
Rebuild(const Mesh& mesh, const Report& report, const Options& options);

/**
 * @brief Caps simple, sufficiently wide open contours while preserving their boundary edges.
 * @param mesh Private version with valid boundary loops.
 * @param report Current list of unoccupied halfedges and effective length thresholds.
 * @param options Optional cap size limit.
 * @return False when the patch would be ambiguous or degenerate.
 */
[[nodiscard]] bool Seal(Mesh& mesh, const Report& report, const Options& options);

/**
 * @brief Resolves intersections by local repair or unions of crossing closed components.
 * @param mesh Private closed input.
 * @param report Current contact selections.
 * @param options Effective user settings.
 * @return True if a candidate suitable for another full inspection was constructed.
 */
[[nodiscard]] bool Resolve(Mesh& mesh, const Report& report, const Options& options);

/**
 * @brief Unions only connected groups of mutually crossing solid shells.
 * @param mesh Closed candidate with distinct intersecting components.
 * @param report Face pairs to resolve.
 * @param shells Precomputed connected components.
 * @return True if all affected groups could be reconstructed.
 */
[[nodiscard]] bool ReconstructExterior(Mesh& mesh, const Report& report, const Shells& shells);

}

#endif
