/**
 * @file inspection.h
 * @brief Validated geometry report and optional replacement for one retained object.
 */
#ifndef APP_SR3D_MODEL_INSPECTION_H
#define APP_SR3D_MODEL_INSPECTION_H

#include "inspection-site.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <vector>

namespace XOS::Sr3d::Detail {
struct ProjectPart;
struct MeshVersion;
struct RepairDiff;

/**
 * @brief Original source findings and an optional rechecked candidate mesh.
 */
struct Inspection {
    /**
     * @brief Coverage, verdict, topology defects, individual open edges, contact
     * groups and modified source polygons in the worker's numbering.
     */
    bool                               complete_  = false;
    bool                               clean_     = false;
    size_t                             topology_  = 0;
    size_t                             open_      = 0;
    size_t                             crossings_ = 0;
    size_t                             changed_   = 0;
    std::shared_ptr<const MeshVersion> candidate_;

    /**
     * @brief A readable mesh with confirmed findings but partial contact coverage.
     */
    bool partial_ = false;

    /**
     * @brief Share the read-only guides when discarding a proposed mesh.
     */
    std::shared_ptr<const InspectionSites> sites_;

    /**
     * @brief Verified boundary cycles. Zero with open edges means the count is unknown.
     */
    std::size_t openings_ = 0;

    /**
     * @brief Output polygon IDs supplied by the doctor for a verified repair candidate.
     */
    std::shared_ptr<const std::vector<std::uint32_t>> inferred_faces_;

    /**
     * @brief Measured result with no reference back to the source or candidate.
     */
    std::shared_ptr<const Inspection> rechecked_;

    /**
     * @brief Immutable display buffers built by the geometry worker.
     */
    std::shared_ptr<const RepairDiff> difference_;

    /**
     * @brief Number of unresolved triangles with exactly coincident local corners.
     * Zero unless this explains every missing face and a surface would remain.
     */
    std::size_t collapsed_ = 0;

    /**
     * @brief Permit only a separate, independently rescanned copy for incomplete input.
     * @return True when a preview can remove collapsed triangles without guessing a shape.
     */
    [[nodiscard]] bool CanCleanCollapsed() const noexcept {
        return partial_ && !complete_ && !clean_ && collapsed_ > 0;
    }

    /**
     * @brief Check the result before offering a commit for a partially scanned source.
     * @return True only for a complete rescan of the requested cleanup.
     */
    [[nodiscard]] bool VerifiedCleanup() const noexcept {
        return CanCleanCollapsed() && changed_ == collapsed_ && candidate_ && rechecked_ &&
               rechecked_->complete_ && !rechecked_->partial_;
    }

    /**
     * @brief Allow isolated closure only with fully identified, otherwise sound boundaries.
     * @return True if each selectable loop can be checked independently.
     */
    [[nodiscard]] bool CanPatch() const noexcept {
        return complete_ && !clean_ && !topology_ && !crossings_ && openings_ &&
               openings_ == Sites(1).size();
    }

    /**
     * @brief Borrow the guides for one row while the report is alive.
     * @param row Signed inspector index, negative for no selection.
     * @return Empty for clean, unavailable or unlocated rows.
     */
    [[nodiscard]] std::span<const InspectionSite> Sites(int row) const noexcept {
        if (!sites_ || row < 0 || static_cast<size_t>(row) >= sites_->size()) {
            return {};
        }
        return (*sites_)[row];
    }
};

/**
 * @brief Recheck repaired candidates in the same world coordinates used for output.
 * @param part Source mesh and evaluated world transform.
 * @param repair Request a candidate when the source needs repair.
 * @param cap Permit filling open boundaries.
 * @param stop Cancellation token for this inspection.
 * @return Findings and an optional verified candidate, owned by the returned report.
 */
[[nodiscard]] Inspection
InspectPart(const ProjectPart& part, bool repair, bool cap, std::stop_token stop = {});

}

#endif
