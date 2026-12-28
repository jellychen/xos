/**
 * @file pipeline.h
 * @brief Selects repair operations without allowing reordering or bypassing final checks.
 */

#ifndef TS_SOUP_DOCTOR_PIPELINE_H
#define TS_SOUP_DOCTOR_PIPELINE_H

#include "options.h"
#include "report.h"
#include "soup/soup.h"

namespace XOS::TS::SoupDoctor {

/**
 * @brief Selects the representation before any geometry correction takes place.
 */
enum class RepairStrategy {
    /**
     * @brief Keep original rings and reconstruct only intersected patches.
     */
    POLYGONS,

    /**
     * @brief Work entirely on triangles, using excision and advancing-front patches.
     */
    TRIANGLES
};

/**
 * @brief Reusable edit policy. Each run owns its working data and always validates the result.
 * @code
 * SoupDoctor::Pipeline pipeline;
 * pipeline.repair_self_intersections_ = false;
 * SoupDoctor::Report report;
 * const bool clean = pipeline.Run(soup, {}, &report);
 * @endcode
 */
struct Pipeline {
    /**
     * @brief Allow incidence edits including winding, fan splitting and corner removal.
     */
    bool repair_manifold_ = true;

    /**
     * @brief Allow seam stitching and polygon caps after incidence cleanup.
     */
    bool repair_watertight_ = true;

    /**
     * @brief Allow clearance displacements and local reconstruction after shell closure.
     */
    bool repair_self_intersections_ = true;

    /**
     * @brief Polygon repair never falls back to global triangulation.
     */
    RepairStrategy strategy_ = RepairStrategy::POLYGONS;

    /**
     * @brief Explicitly discard smaller components in the triangle path, counting triangles.
     * This can remove valid parts and cavities. Leave disabled to preserve separate shells.
     */
    bool keep_largest_component_ = false;

    /**
     * @brief Allow local removal of degenerate edges, collapsed rings and supported slivers.
     * @details Disabling this stage rejects a degenerate input before conversion. Incidence
     * edits also require repair_manifold_. Final verification always checks degeneracy.
     */
    bool repair_degeneracies_ = true;

    /**
     * @brief Runs enabled stages in dependency order. An unmet prerequisite stops the run.
     * @param soup Input replaced only after successful validation.
     * @param options Geometry and preservation constraints for this run.
     * @param remaining Optional diagnostics of the retained mesh and all attempted stages.
     * @return True only for a verified solid, including an unchanged clean input.
     * @throws std::invalid_argument For invalid tolerances.
     */
    [[nodiscard]] bool Run(Soup& soup, const Options& options = {}, Report* remaining = nullptr)
        const;
};

}

#endif
