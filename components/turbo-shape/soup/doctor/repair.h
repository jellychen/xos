/**
 * @file repair.h
 * @brief Declares private operations on unpublished polygon candidates.
 */

#ifndef TS_SOUP_DOCTOR_REPAIR_H
#define TS_SOUP_DOCTOR_REPAIR_H

#include "geometry.h"

namespace XOS::TS::SoupDoctor::Detail {

struct ClosurePlan;

/**
 * @brief Verifies that all thresholds are meaningful before accessing any geometry.
 * @param options User-supplied distances.
 * @throws std::invalid_argument For invalid tolerances.
 */
void Validate(const Options& options);

/**
 * @brief Certifies material occupancy at design points before releasing the candidate BVH.
 * @param geometry Closed, intersection-free candidate.
 * @param map Vertex thresholds in the same working numbering.
 * @param samples Points supplied by the caller in model units.
 * @param solid Required material state.
 * @param failed Receives indices of ambiguous or misclassified points.
 * @return True only when all three ray directions agree away from the surface.
 */
[[nodiscard]] bool CheckSamples(
    const Geometry&        geometry,
    const PolygonMap&      map,
    std::span<const Point> samples,
    bool                   solid,
    std::vector<size_t>&   failed);

/**
 * @brief Limits drift of surviving edges and the six outer support planes before publication.
 * @param source Input with the original measurements.
 * @param map Oriented candidate using the original vertex provenance.
 * @param options Local motion fraction and explicit length budgets.
 * @param details Receives the worst deviations, also on a rejected edit.
 * @param guidance Optional support points added by a private closure policy.
 * @return True when surviving features and global extents meet the requested bounds.
 */
[[nodiscard]] bool PreservesFeatures(
    const Soup&        source,
    const PolygonMap&  map,
    const Options&     options,
    RepairDetails&     details,
    const ClosurePlan* guidance);

/**
 * @brief Reorders crossed face rings only when all original neighbors prove one simple cycle.
 * @param soup Unmodified input with physical corner indices.
 * @param restored Private output with synchronized indices and UVs.
 * @param faces Receives the original ids of all recovered faces.
 * @return True when at least one complete perimeter has been recovered.
 */
[[nodiscard]] bool RestoreContours(const Soup& soup, Soup& restored, std::vector<uint32_t>& faces);

/**
 * @brief Finds exact positional duplicates among finite vertices.
 * @param soup Original input.
 * @param report Receives sorted vertex indices.
 */
void Coincidences(const Soup& soup, Report& report);

/**
 * @brief Traces the only simple perimeter left after cancelling internal fragment edges.
 * @param fragments Oriented polygons that use the same indices along shared sides.
 * @return Empty for competing successors, holes, open chains or multiple loops.
 */
[[nodiscard]] Ring TracePerimeter(std::span<const Ring> fragments);

/**
 * @brief Collapses only new seam edges that become shorter than the output tolerance.
 * @param map Clipped working rings at the final coordinate precision.
 * @param original Number of working vertices before clipping.
 * @param details Receives the number of merged seam corners.
 * @return False on a pinched ring, deletion of an entire part or a transitive overrun.
 */
[[nodiscard]] bool CollapseCuts(PolygonMap& map, size_t original, RepairDetails& details);

/**
 * @brief Normalizes short sides and thin triangles without deleting separated components.
 * @param map Private candidate.
 * @param options Relative quality target for generated triangles.
 * @param details Counts discarded polygons and collapsed sides.
 * @return True if no isolated part would disappear.
 */
[[nodiscard]] bool Normalize(PolygonMap& map, const Options& options, RepairDetails& details);

/**
 * @brief Restores wall segments from two surviving profiles with different sampling.
 * @param map Candidate mesh including provisional hole caps.
 * @param firstCap First newly appended face.
 * @param slots Reusable vertex table from the completed boundary walk.
 * @param sides Reusable directed boundary storage.
 * @param details Receives the size of each resulting cap.
 */
void RestoreProfiles(
    PolygonMap&        map,
    size_t             firstCap,
    Ring&              slots,
    std::vector<Edge>& sides,
    RepairDetails&     details);

/**
 * @brief Replaces nested lids with a shared patch before single-loop profile fitting.
 * @param map Working surface with provisional cap rings.
 * @param firstCap First provisional cap.
 * @param details Receives accepted inner rim counts and updated cap sizes.
 * @return False if a nested opening cannot be joined unambiguously.
 */
[[nodiscard]] bool BridgeRims(PolygonMap& map, size_t firstCap, RepairDetails& details);

/**
 * @brief Repairs openings after fan separation and degenerate face removal.
 * @param map Private candidate.
 * @param options Distance limits and cap budget.
 * @param enabled Whether to edit any open edges.
 * @param details Receives sizes of caps and the number of stitched edge pairs.
 * @param guidance Optional policy for the initial closure only.
 * @return False for an unclosed or ambiguous boundary.
 */
[[nodiscard]] bool Seal(
    PolygonMap&    map,
    const Options& options,
    bool           enabled,
    RepairDetails& details,
    ClosurePlan*   guidance = nullptr);

/**
 * @brief Removes internal cuts exposed by the contraction of short generated edges.
 * @param map Clipped surface with original source ids still in face order.
 * @param original Points predating the intersection.
 */
void RejoinCuts(PolygonMap& map, size_t original);

/**
 * @brief Reconstructs exterior regions only in components involved in a crossing.
 * @param map Private candidate.
 * @param geometry Complete contact pairs, triangle positions and shell labels.
 * @param options Optional shell role hints from the original input.
 * @param details Receives ambiguous shell representatives on classification failure.
 * @return True if the resulting boundary can be audited.
 */
[[nodiscard]] bool
Exterior(PolygonMap& map, const Geometry& geometry, const Options& options, RepairDetails& details);

/**
 * @brief Resolves independent self contacts without changing existing vertices.
 * @param map Polygon candidate awaiting cross-shell reconstruction.
 * @param geometry Complete candidate index.
 * @param options Protected input faces.
 * @return Number of polygon subdivisions applied.
 */
[[nodiscard]] size_t
UnfoldRegions(PolygonMap& map, const Geometry& geometry, const Options& options);

/**
 * @brief Reconsiders modeling diagonals when two input polygons emit the same triangle.
 * @param source Original polygon data before the triangles lost their shared boundaries.
 * @param options Protected faces and trimming tolerances.
 * @param ancestry Corner offsets of the initial decomposition, including duplicated rings.
 * @param triangles Temporary triangle stream, with owner slots and index counts unchanged.
 * @return Number of source decompositions replaced without changing positions or boundaries.
 */
[[nodiscard]] size_t RepairSharedEars(
    const Soup&       source,
    const Options&    options,
    const PolygonMap& ancestry,
    Soup&             triangles);

/**
 * @brief Searches for a bounded sequence of diagonal swaps within the same source faces.
 * @param map Candidate topology, restored when clearance fails.
 * @param geometry Complete contact list, updated only after successful validation.
 * @param options Source face locks for this repair.
 * @return Number of accepted flips, or zero if the original representation was retained.
 */
[[nodiscard]] size_t RepairDiagonals(PolygonMap& map, Geometry& geometry, const Options& options);

/**
 * @brief Separates coincident fans when a float coordinate step exceeds the usual motion budget.
 * @param map Original candidate, replaced only after the entire trial is certified.
 * @param geometry Contact index updated on success.
 * @param options Individual tolerances including the user supplied deviation bound.
 * @param triangular Require every generated strip to be a triangle mesh.
 * @param marked Contact vertices with separate topological fans.
 * @param shifts Permitted local directions before single-precision rounding.
 * @param shortest Shortest incident edge at each vertex.
 * @param details Accumulated displacement counts and maximum accepted displacement.
 * @return True for a closed, nondegenerate trial without any remaining contact.
 */
[[nodiscard]] bool RefineFans(
    PolygonMap&                                 map,
    Geometry&                                   geometry,
    const Options&                              options,
    bool                                        triangular,
    const std::vector<bool>&                    marked,
    std::span<const std::pair<uint32_t, Point>> shifts,
    std::span<const double>                     shortest,
    RepairDetails&                              details);

/**
 * @brief Removes point and edge contacts or locally unfolds a self-crossing fan.
 * @param map Private candidate.
 * @param geometry Original contact selections.
 * @param options Local motion limits.
 * @param triangular Require triangulated output for new clearance strips.
 * @param details Records the number and amplitude of displaced points.
 * @return True for local clearance. The updated geometry may retain distant contact pairs.
 */
[[nodiscard]] bool Separate(
    PolygonMap&    map,
    Geometry&      geometry,
    const Options& options,
    bool           triangular,
    RepairDetails& details);

}

#endif
