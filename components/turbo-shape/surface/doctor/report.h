/**
 * @file report.h
 * @brief Diagnostics for one specific version of a polygonal surface.
 */

#ifndef TS_SURFACE_DOCTOR_REPORT_H
#define TS_SURFACE_DOCTOR_REPORT_H

#include "intersection-group.h"
#include "repair-error.h"

#include "surface/edge.h"
#include "surface/halfedge.h"
#include "surface/vertex.h"

namespace XOS::TS::Surface::Doctor {

/**
 * @brief Owns diagnostic selections referring to the inspected version before any renumbering.
 */
struct Report {
    /**
     * @brief Failure stage, set only when Repair returned false. Selections refer to the input.
     */
    RepairError repair_error_ = RepairError::NONE;

    /**
     * @brief Effective length and area tolerances in model units and square model units.
     */
    double length_ = 0;
    double area_   = 0;

    /**
     * @brief Whether the live connectivity, vertex fans and nonzero polygon geometry passed.
     */
    bool manifold_ = false;

    /**
     * @brief Nonempty manifold with no unoccupied halfedge, independent of self-intersections.
     */
    bool watertight_ = false;

    /**
     * @brief False when damaged or untriangulable rings prevented a complete contact search.
     */
    bool complete_ = false;

    /**
     * @brief All unoccupied live sides, including distinct rims on disconnected components.
     */
    std::vector<Halfedge> open_halfedges_;

    /**
     * @brief Unreferenced vertices and vertices with nonfinite positions.
     */
    std::vector<Vertex> isolated_vertices_;
    std::vector<Vertex> invalid_vertices_;

    /**
     * @brief Edges at or below the length threshold, including collapsed endpoints.
     */
    std::vector<Edge> degenerate_edges_;

    /**
     * @brief Faces with too few sides, insufficient area or near-zero effective altitude.
     */
    std::vector<Face> degenerate_faces_;

    /**
     * @brief Broken or unsupported polygons excluded from the triangle contact search.
     */
    std::vector<Face> unresolved_faces_;

    /**
     * @brief Independent selections for disconnected self-intersection regions.
     */
    std::vector<IntersectionGroup> intersections_;

    /**
     * @brief All faces of closed shells whose orientation disagrees with containment depth.
     */
    std::vector<Face> reversed_faces_;

    /**
     * @brief One representative per closed shell with insufficient signed volume.
     */
    std::vector<Face> zero_volume_shells_;

    /**
     * @brief Accepts inspected open patches and applies solid checks to closed inputs.
     * @return False for incomplete checks, invalid incidence, degeneracy or contact.
     */
    [[nodiscard]] bool IsCleanSurface() const noexcept {
        return (watertight_ || !open_halfedges_.empty()) && manifold_ && complete_ &&
               isolated_vertices_.empty() && invalid_vertices_.empty() &&
               degenerate_edges_.empty() && degenerate_faces_.empty() &&
               unresolved_faces_.empty() && intersections_.empty() && reversed_faces_.empty() &&
               zero_volume_shells_.empty();
    }

    /**
     * @brief Requires a closed manifold with a complete and clean geometric inspection.
     * @return True when all solid acceptance tests passed.
     */
    [[nodiscard]] bool IsClean() const noexcept {
        return watertight_ && open_halfedges_.empty() && IsCleanSurface();
    }
};

}

#endif
