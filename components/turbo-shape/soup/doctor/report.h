/**
 * @file report.h
 * @brief Keeps all repair diagnostics in the numbering of the returned Soup.
 */

#ifndef TS_SOUP_DOCTOR_REPORT_H
#define TS_SOUP_DOCTOR_REPORT_H

#include "intersection-group.h"
#include "repair-details.h"

#include <cstddef>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Failed stage of an unpublished repair.
 */
enum class RepairError {
    /**
     * @brief No failure.
     */
    NONE,
    /**
     * @brief Invalid layout or position.
     */
    INVALID_INPUT,
    /**
     * @brief Ambiguous connectivity.
     */
    TOPOLOGY,
    /**
     * @brief Unsealable opening.
     */
    BOUNDARY,
    /**
     * @brief Incomplete intersection search.
     */
    INCOMPLETE,
    /**
     * @brief Unresolved contact.
     */
    INTERSECTION,
    /**
     * @brief Failed final geometry or packed attribute test.
     */
    VALIDATION,

    /**
     * @brief A protected face, edit count or distance budget prevented publication.
     */
    PRESERVATION,

    /**
     * @brief Crossing internal shells lack unique material roles. See ambiguous_shells_.
     */
    AMBIGUOUS_MATERIAL,

    /**
     * @brief The input contains degenerate elements and their cleanup was explicitly disabled.
     */
    DEGENERATE
};

using Edge = std::array<uint32_t, 2>;

/**
 * @brief Selections refer to the inspected model or to the original model after a failed edit.
 */
struct Report {
    /**
     * @brief Per-stage measurements for Repair or Pipeline::Run, empty for inspection.
     */
    RepairDetails details_;

    /**
     * @brief Stage that prevented publication, independent of the inspection results.
     */
    RepairError repair_error_ = RepairError::NONE;

    /**
     * @brief All polygon ranges, positions and attribute lengths were readable.
     */
    bool valid_ = false;

    /**
     * @brief All vertices have one consistent incident fan, possibly with boundary.
     */
    bool manifold_ = false;

    /**
     * @brief Closed oriented incidence. An intersection test is still necessary.
     */
    bool watertight_ = false;

    /**
     * @brief Every source polygon participated in the contact search.
     */
    bool complete_ = false;

    /**
     * @brief Directed vertex pairs with a single incident polygon.
     */
    std::vector<Edge> open_edges_;

    /**
     * @brief Unordered vertex pairs shared by more than two polygons.
     */
    std::vector<Edge> non_manifold_edges_;

    /**
     * @brief Pairs used twice in the same direction before orientation correction.
     */
    std::vector<Edge> inconsistent_edges_;

    /**
     * @brief Endpoint pairs at or below the effective length tolerance.
     */
    std::vector<Edge> degenerate_edges_;

    /**
     * @brief Vertices outside the retained face rings.
     */
    std::vector<uint32_t> isolated_vertices_;

    /**
     * @brief Position slots containing a nonfinite coordinate.
     */
    std::vector<uint32_t> invalid_vertices_;

    /**
     * @brief Original vertices split into disconnected incident fans.
     */
    std::vector<uint32_t> non_manifold_vertices_;

    /**
     * @brief Vertex ids participating in exact position coincidences, sorted by source id.
     */
    std::vector<uint32_t> coincident_vertices_;

    /**
     * @brief Redundant copies of an earlier ring, including opposite winding.
     */
    std::vector<uint32_t> duplicate_faces_;

    /**
     * @brief Polygons with collapsed corners, insufficient altitude or insufficient area.
     */
    std::vector<uint32_t> degenerate_faces_;

    /**
     * @brief Polygons for which no complete decomposition was available.
     */
    std::vector<uint32_t> unresolved_faces_;

    /**
     * @brief Polygons with winding opposite to the shell nesting parity.
     */
    std::vector<uint32_t> reversed_faces_;

    /**
     * @brief One representative polygon for each shell without measurable volume.
     */
    std::vector<uint32_t> zero_volume_shells_;

    /**
     * @brief Independent contacts, including any confirmed before an incomplete scan.
     */
    std::vector<IntersectionGroup> intersections_;

    /**
     * @brief Modified or removed face ids in the pre-edit numbering of a successful repair.
     */
    std::vector<uint32_t> changed_faces_;

    /**
     * @brief Number of original rings retained with their positions and winding.
     */
    size_t retained_faces_ = 0;

    /**
     * @brief True if the edit exceeded a locality limit or its distance could not be bounded.
     */
    bool preservation_failed_ = false;

    /**
     * @brief Requires closed topology, positive material orientation and a complete clear scan.
     * @return True only when there are no remaining defects.
     */
    [[nodiscard]] bool IsClean() const noexcept;

    /**
     * @brief Tests for any reported collapsed edge or face, independent of mesh closure.
     * @return True when either selection contains an original element.
     */
    [[nodiscard]] bool HasDegeneracies() const noexcept;
};

}

#endif
