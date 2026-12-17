/**
 * @file doctor.h
 * @brief Inspects and transactionally repairs polygon surfaces in model coordinates.
 */

#ifndef TS_SURFACE_DOCTOR_DOCTOR_H
#define TS_SURFACE_DOCTOR_DOCTOR_H

#include "options.h"
#include "report.h"

#include "surface/mesh.h"

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Separates an incomplete search from a proven contact or a completed clear search.
 */
enum class IntersectionStatus {
    /**
     * @brief Every polygon was tested and no unintended contact was found.
     */
    CLEAR,

    /**
     * @brief At least one nonincident contact was found.
     */
    INTERSECTING,

    /**
     * @brief Invalid or incomplete face geometry prevented classification.
     */
    INCOMPLETE
};

/**
 * @brief Checks closed manifold incidence without running a triangle intersection query.
 * @param mesh Read-only input surface.
 * @param openings Optional destination for every open halfedge in slot order.
 * @return True for a nonempty manifold with no unoccupied halfedges.
 */
[[nodiscard]] bool IsWatertight(const Mesh& mesh, std::vector<Halfedge>* openings = nullptr);

/**
 * @brief Stops the contact search as soon as a hit is confirmed.
 * @param mesh Read-only input surface.
 * @return Clear, intersecting or incomplete if any face cannot be inspected.
 */
[[nodiscard]] IntersectionStatus CheckSelfIntersections(const Mesh& mesh);

/**
 * @brief Reports all detected regions with the original intersecting faces and face pairs.
 * @param mesh Read-only input surface.
 * @param groups Replaced with the independent contact selections in deterministic order.
 * @param unresolved Optional output for faces excluded from the triangle test.
 * @return Incomplete if any polygon could not be tested. Other detected pairs are still returned.
 */
[[nodiscard]] IntersectionStatus FindSelfIntersections(
    const Mesh&                     mesh,
    std::vector<IntersectionGroup>& groups,
    std::vector<Face>*              unresolved = nullptr);

/**
 * @brief Collects boundary, degeneracy and intersection selections without modifying the input.
 * @param mesh Borrowed mesh including any tombstones.
 * @param options Nonnegative finite tolerances and repair limits.
 * @return Report tied to this specific version of the mesh.
 * @throws std::invalid_argument For negative or nonfinite tolerances.
 */
[[nodiscard]] Report Inspect(const Mesh& mesh, const Options& options = {});

/**
 * @brief Stitches seams, removes degeneracies, seals holes and resolves self-intersections.
 * @param mesh Editable surface. Save a snapshot before repair to keep an undo branch.
 * @param options Nonnegative finite tolerances and repair limits.
 * @param remaining Optional report on the live mesh after success or failure.
 * @return True for a clean solid. Failure leaves all original handles and attributes untouched.
 * @throws std::invalid_argument For negative or nonfinite tolerances.
 * @details Reacquire handles after a successful rebuild. No changes are made to clean meshes.
 */
[[nodiscard]] bool Repair(Mesh& mesh, const Options& options = {}, Report* remaining = nullptr);

}

#endif
