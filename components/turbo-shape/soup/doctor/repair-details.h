/**
 * @file repair-details.h
 * @brief Tracks individual operations even when the candidate is rolled back.
 */

#ifndef TS_SOUP_DOCTOR_REPAIR_DETAILS_H
#define TS_SOUP_DOCTOR_REPAIR_DETAILS_H

#include "stage.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace XOS::TS::SoupDoctor {

/**
 * @brief Candidate measurements. Only committed repairs affect the returned model.
 */
struct RepairDetails {
    /**
     * @brief Explicit conversion of the input, disabled on the polygon path.
     */
    Stage triangulation_;

    /**
     * @brief Incidence, fan splitting and local orientation.
     */
    Stage manifold_;

    /**
     * @brief Boundary pairing and capping.
     */
    Stage watertight_;

    /**
     * @brief Contact classification and clearance or exterior reconstruction.
     */
    Stage self_intersections_;

    /**
     * @brief Shell orientation, packing, complete audit and preservation checks.
     */
    Stage validation_;

    /**
     * @brief True only if a new candidate replaced the original buffers.
     */
    bool committed_ = false;

    /**
     * @brief Original representative faces of shells with missing or conflicting material roles.
     */
    std::vector<uint32_t> ambiguous_shells_;

    /**
     * @brief Number of inner rims linked to outer rims instead of closing their bores.
     */
    size_t bridged_rims_ = 0;

    /**
     * @brief Original vertex loops requiring inferred closure, before any partition.
     * Available on rollback too. A new cut point has no source and uses UINT32_MAX.
     */
    std::vector<std::vector<uint32_t>> inferred_rims_;

    /**
     * @brief Euler characteristic of the closed candidate at publication, including cavities.
     */
    int64_t euler_ = 0;

    /**
     * @brief Indices in Options::solid_samples_ outside material or too near a surface.
     */
    std::vector<size_t> failed_solid_samples_;

    /**
     * @brief Indices in Options::void_samples_ filled by material or too near a surface.
     */
    std::vector<size_t> failed_void_samples_;

    /**
     * @brief Connected boundary shells in the candidate at publication.
     */
    size_t shells_ = 0;

    /**
     * @brief Output faces inferred from missing surfaces, valid only for committed edits.
     */
    std::vector<uint32_t> inferred_faces_;

    /**
     * @brief Number of original polygons including invalid ones.
     */
    size_t input_faces_ = 0;

    /**
     * @brief Face count of the retained version, also on failure.
     */
    size_t output_faces_ = 0;

    /**
     * @brief Original polygons affected by a packed candidate rejected during validation.
     * The returned Soup still owns the original faces when this list is populated.
     */
    std::vector<uint32_t> rejected_faces_;

    /**
     * @brief Additional vertex slots created for disconnected fans.
     */
    size_t split_vertices_ = 0;

    /**
     * @brief Redundant or collapsed input faces discarded before hole repair.
     */
    size_t removed_faces_ = 0;

    /**
     * @brief Short-edge unions and repeated corners removed before seam stitching.
     */
    size_t collapsed_edges_ = 0;

    /**
     * @brief Face reversals applied during adjacency propagation and final shell orientation.
     */
    size_t flipped_faces_ = 0;

    /**
     * @brief Number of directed open edges after fan normalization.
     */
    size_t boundary_edges_ = 0;

    /**
     * @brief Pairs of opposing boundary edges aligned by mutual nearest matches.
     */
    size_t stitched_pairs_ = 0;

    /**
     * @brief Long boundary sides subdivided to match opposing chains without adding caps.
     */
    size_t conformed_edges_ = 0;

    /**
     * @brief Number of edges of each new cap, in tracing order.
     */
    std::vector<uint32_t> cap_sizes_;

    /**
     * @brief Number of invalid temporary triangle pairs after boundary repair.
     */
    size_t contact_pairs_ = 0;

    /**
     * @brief Internal diagonals replaced to clear folds or thin ears without moving vertices.
     */
    size_t flipped_diagonals_ = 0;

    /**
     * @brief Number of displaced working vertices after local contact clearance.
     */
    size_t moved_vertices_ = 0;

    /**
     * @brief Largest local clearance move in model units, excluding cuts and seam merges.
     */
    double max_displacement_ = 0.;

    /**
     * @brief Input polygons converted by the explicitly selected triangle path.
     */
    size_t triangulated_faces_ = 0;

    /**
     * @brief Detached components removed under the explicit largest-component policy.
     */
    size_t discarded_components_ = 0;

    /**
     * @brief Intersecting triangles and neighboring rings removed before patch reconstruction.
     */
    size_t excised_triangles_ = 0;

    /**
     * @brief Completed triangle excision and refill attempts.
     */
    size_t patch_passes_ = 0;

    /**
     * @brief Whether crossing shells required rebuilding their exterior.
     */
    bool reconstructed_exterior_ = false;

    /**
     * @brief Faces reordered from intact surrounding sides during a contour retry.
     */
    std::vector<uint32_t> restored_contours_;

    /**
     * @brief True when the output contains inferred geometry with no original surface samples.
     */
    bool inferred_surface_ = false;

    /**
     * @brief Maximum fractional motion along surviving original edges, measured before packing.
     */
    double max_local_motion_ = 0.;

    /**
     * @brief Largest change of an axis-aligned outer support plane in model units.
     */
    double support_deviation_ = 0.;

    /**
     * @brief Local normalization before closure. Import and conversion retain their own timing.
     */
    Stage degeneracies_;

    /**
     * @brief Original faces removed on a retry after verifying their surviving edge support.
     */
    std::vector<uint32_t> supported_slivers_;
};

}

#endif
