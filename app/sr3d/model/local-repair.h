/**
 * @file local-repair.h
 * @brief Independently verified local repairs on detached meshes.
 */
#ifndef APP_SR3D_MODEL_LOCAL_REPAIR_H
#define APP_SR3D_MODEL_LOCAL_REPAIR_H

#include "inspection.h"
#include "repair-plan.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Prepare a copy without triangles whose local corners coincide exactly.
 * @param part Immutable mesh used to produce the incomplete inspection.
 * @param source Partial findings for that mesh.
 * @param stop Cancellation ticket of the preview worker.
 * @return Unchanged findings on failure, otherwise a draft and a complete follow-up report.
 */
[[nodiscard]] Inspection PreviewCleanup(
    const ProjectPart& part,
    const Inspection&  source,
    std::stop_token    stop = {});

/**
 * @brief Fill just the requested cycles and independently verify all remaining defects.
 * @param part Snapshot in the same placement used for the diagnosis.
 * @param source Source report with complete simple cycles.
 * @param plan Local scope and optional maximum diameter.
 * @param current Index of the focused opening, if any.
 * @param stop Current worker ticket.
 * @return Original report with a verified candidate only when every requested cap succeeded.
 */
[[nodiscard]] Inspection PatchOpenings(
    const ProjectPart& part,
    const Inspection&  source,
    const RepairPlan&  plan,
    std::size_t        current,
    std::stop_token    stop = {});

}
#endif
