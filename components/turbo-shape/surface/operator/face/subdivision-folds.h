/**
 * @file subdivision-folds.h
 * @brief Guards unpublished refinement levels against newly folded or intersecting patches.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_SUBDIVISION_FOLDS_H
#define TS_SURFACE_OPERATOR_FACE_SUBDIVISION_FOLDS_H

#include "subdivision-report.h"
#include "surface/doctor/report.h"
#include "surface/mesh.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Checks the full solid or open surface, including every face triangulation.
 * @param mesh Control cage or candidate.
 * @param audit Receives the diagnostic selections for this exact version.
 * @return True when all occupied polygons are printable or valid open surface patches.
 */
[[nodiscard]] bool InspectSubdivision(const Mesh& mesh, Doctor::Report& audit);

/**
 * @brief Reduces displacement only on a failed child patch, retaining all slots and charts.
 * @param parent Valid control cage before this level.
 * @param child Unpublished child. Discard after failure.
 * @param audit Defective faces in the unchanged child's index space.
 * @param report Accumulates the number and magnitude of successful local adjustments.
 * @return True only after a complete surface check on the adjusted version.
 */
[[nodiscard]] bool PreventFolds(
    const Mesh&                 parent,
    Mesh&                       child,
    const Doctor::Report&       audit,
    FaceOps::SubdivisionReport& report);

}

#endif
