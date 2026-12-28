/**
 * @file doctor.h
 * @brief Inspects and transactionally repairs polygon soups in native Soup storage.
 */

#ifndef TS_SOUP_DOCTOR_DOCTOR_H
#define TS_SOUP_DOCTOR_DOCTOR_H

#include "pipeline.h"

namespace XOS::TS::SoupDoctor {

/**
 * @brief Result of a contact query on the original polygon stream.
 */
enum class IntersectionStatus {
    /**
     * @brief Every polygon was verified.
     */
    CLEAR,
    /**
     * @brief At least one unintended contact was found.
     */
    INTERSECTING,
    /**
     * @brief At least one polygon could not be classified.
     */
    INCOMPLETE
};

/**
 * @brief Tests directed vertex fans without requiring a closed solid.
 * @param soup Read-only polygon buffers.
 * @return True for a consistent surface, including valid open surfaces.
 */
[[nodiscard]] bool IsManifold(const Soup& soup);

/**
 * @brief Tests closure without searching for intersections.
 * @param soup Read-only polygon buffers.
 * @return True for a nonempty closed manifold.
 */
[[nodiscard]] bool IsWatertight(const Soup& soup);

/**
 * @brief Finds edges shared by more than two source polygons, counting duplicate faces.
 * @param soup Original polygons with distinct vertex ids within each ring.
 * @param edges Replaced with unique, sorted pairs of increasing vertex ids.
 * @return True for a complete scan. Invalid rings clear the output and return false.
 */
[[nodiscard]] bool FindNonManifoldEdges(const Soup& soup, std::vector<Edge>& edges);

/**
 * @brief Finds the oriented boundary half-edges incident to exactly one source polygon.
 * @param soup Original polygons with distinct vertex ids within each ring.
 * @param edges Replaced with endpoint ids in source winding, sorted by undirected edge.
 * @return True for a complete scan. Invalid rings clear the output and return false.
 */
[[nodiscard]] bool FindOpenEdges(const Soup& soup, std::vector<Edge>& edges);

/**
 * @brief Collects both edge selections in a single pass over the unmodified polygons.
 * @param soup Original polygons with distinct vertex ids within each ring.
 * @param nonManifold Edges with more than two incident faces, in increasing endpoint order.
 * @param open Directed edges with one incident face, separate from nonManifold.
 * @return False with empty selections for aliased outputs or invalid input.
 */
[[nodiscard]] bool
FindEdgeDefects(const Soup& soup, std::vector<Edge>& nonManifold, std::vector<Edge>& open);

/**
 * @brief Selects short sides and degenerate polygons without building a contact tree.
 * @param soup Original polygon stream, including rings with fewer than three corners.
 * @param edges Receives sorted, unique undirected endpoint pairs in original numbering.
 * @param faces Receives original face ids with collapsed corners or insufficient area or height.
 * @param options Component-relative and absolute length and area thresholds.
 * @return True for a complete scan, including when both selections are empty. Unreadable
 * geometry clears both outputs and returns false.
 * @throws std::invalid_argument For invalid tolerances.
 */
[[nodiscard]] bool FindDegeneracies(
    const Soup&            soup,
    std::vector<Edge>&     edges,
    std::vector<uint32_t>& faces,
    const Options&         options = {});

/**
 * @brief Stops after the first confirmed contact.
 * @param soup Read-only polygon buffers.
 * @return Clear, intersecting or incomplete for untestable input.
 */
[[nodiscard]] IntersectionStatus CheckSelfIntersections(const Soup& soup);

/**
 * @brief Locates contact groups in original polygon numbers.
 * @param soup Read-only polygon buffers.
 * @param groups Replaced with the confirmed groups.
 * @return Incomplete if some polygons could not be tested.
 */
[[nodiscard]] IntersectionStatus FindSelfIntersections(
    const Soup&                     soup,
    std::vector<IntersectionGroup>& groups);

/**
 * @brief Selects each original polygon involved in any confirmed contact once.
 * @param soup Read-only polygon buffers.
 * @param faces Replaced with sorted, unique polygon ids, including any confirmed partial hits.
 * @return Clear, intersecting or incomplete if some polygons could not be tested.
 */
[[nodiscard]] IntersectionStatus FindSelfIntersectingFaces(
    const Soup&            soup,
    std::vector<uint32_t>& faces);

/**
 * @brief Examines connectivity, degeneracies, contacts and shell orientations.
 * @param soup Read-only polygon buffers.
 * @param options Model-space thresholds and local repair limits.
 * @return Diagnostic selections in source numbering.
 * @throws std::invalid_argument For invalid tolerances.
 */
[[nodiscard]] Report Inspect(const Soup& soup, const Options& options = {});

/**
 * @brief Publishes only a verified closed solid. Leaves clean meshes and failed edits untouched.
 * @param soup Model to repair. Reacquire borrowed views after a successful edit.
 * @param options Model-space thresholds and local repair limits.
 * @param remaining Optional diagnostics for the version retained by the caller.
 * @return True for a clean or successfully repaired model.
 * @throws std::invalid_argument For invalid tolerances.
 */
[[nodiscard]] bool Repair(Soup& soup, const Options& options = {}, Report* remaining = nullptr);

}

#endif
