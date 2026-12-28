/**
 * @file repair-report.h
 * @brief Describes the outcome and residual defects of source mesh repair.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_REPAIR_REPORT_H
#define TS_SOLID_MESH_REPAIR_REPORT_H

#include <cstddef>

namespace XOS::TS::Solid {

/**
 * @brief Counts changes and remaining defects of a detached repair pass.
 */
struct MeshRepairReport {
    /**
     * @brief Input and final triangle counts.
     */
    std::size_t triangles_before_ = 0, triangles_after_ = 0;

    /**
     * @brief Duplicate facets discarded, open edges split and crowded facets detached.
     */
    std::size_t facets_doubled_ = 0, edges_split_ = 0, facets_unhooked_ = 0;

    /**
     * @brief Filled boundary loops and newly inserted cap triangles.
     */
    std::size_t holes_filled_ = 0, triangles_added_ = 0;

    /**
     * @brief Discarded debris components and triangles removed across all passes.
     */
    std::size_t pieces_removed_ = 0, triangles_removed_ = 0;

    /**
     * @brief Thin triangles removed, folds flattened and crowded corners merged.
     */
    std::size_t slivers_removed_ = 0, folds_laid_flat_ = 0, corners_merged_ = 0;

    /**
     * @brief Edges with one or more than two uses and ambiguous sheet rims.
     */
    std::size_t open_edges_ = 0, crowded_edges_ = 0, sheets_left_open_ = 0;

    /**
     * @brief Whether separate closed components sharing an edge were identified.
     */
    bool shells_sharing_edges_ = false;

    /**
     * @brief Tests edge counts alone. ReconstructMesh separately checks geometry and fans.
     * @return True if every retained edge has exactly two uses.
     */
    [[nodiscard]] bool Closed() const noexcept {
        return open_edges_ == 0 && crowded_edges_ == 0;
    }
};

}

#endif
