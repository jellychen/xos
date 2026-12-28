/**
 * @file operations.h
 * @brief Dispatch points for the three kinds of sculpting edits.
 */

#ifndef TS_SCULPTER_BRUSHES_OPERATIONS_H
#define TS_SCULPTER_BRUSHES_OPERATIONS_H

#include "sculpter/stroke/footprint.h"
#include "surface/edge.h"
#include <set>
#include <stop_token>

namespace XOS::TS::Surface {
class Mesh;
}

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Applies a geometry brush and validates every incident polygon before publication.
 * @param target COW candidate initially identical to the source.
 * @param source Immutable version sampled by the brush.
 * @param start Version retained at the start of the stroke.
 * @param origin Initial reference for displacement brushes.
 * @param footprint Reusable measurements and per-vertex displacements.
 * @param stop Suppress extra deformation passes and retries after cancellation.
 * @return True when at least one point moved and the entire affected patch is valid.
 */
[[nodiscard]] bool Deform(
    SculptMesh&                  target,
    const SculptMesh&            source,
    const SculptMesh&            start,
    const SculptMesh::Positions& origin,
    Footprint&                   footprint,
    const std::stop_token&       stop = {});

/**
 * @brief Applies a mask, face-group or vertex paint operation to a private candidate.
 * @param target Version receiving new attributes.
 * @param source Immutable neighborhood samples.
 * @param start Stroke-start mesh, retained for pigment opacity.
 * @param footprint Reflected and masked brush weights.
 * @return True only after a value actually changed.
 */
[[nodiscard]] bool Paint(
    Surface::Mesh&       target,
    const Surface::Mesh& source,
    const Surface::Mesh& start,
    const Footprint&     footprint);

/**
 * @brief Paint on a native COW version using the same stroke kernel.
 */
[[nodiscard]] bool Paint(
    SculptMesh&       target,
    const SculptMesh& source,
    const SculptMesh& start,
    const Footprint&  footprint);

/**
 * @brief Bisects eligible edges of a local patch without introducing T-junctions.
 * @param target Private candidate receiving interpolated attributes.
 * @param origin Initial positions used for reference displacement.
 * @param footprint Symmetric region and edge-length settings.
 * @return True if no edge needs splitting or every affected polygon was safely refined.
 */
[[nodiscard]] bool Refine(Surface::Mesh& target, const Surface::Mesh& origin, Footprint& footprint);

/**
 * @brief Solves patch-local stretch constraints while pinning exterior vertices.
 * @param source Undeformed mesh for this solver step.
 * @param footprint Unconstrained handle motion on input and corrected displacements on output.
 * @param stop Cancel before publishing an incomplete iteration.
 * @throws std::bad_alloc If the patch workspace cannot be allocated.
 */
void SolveCloth(const SculptMesh& source, Footprint& footprint, const std::stop_token& stop = {});

/**
 * @brief Finish the fractional relaxation budget on the active vertex fan.
 * @param source Immutable unmodified surface.
 * @param footprint Single-pass deltas in, complete displacements out.
 * @param remaining Fractional number of local relaxation passes.
 */
void SmoothIterations(const SculptMesh& source, Footprint& footprint, double remaining);

/**
 * @brief Extend boundary handle influence smoothly into the connected interior.
 * @param source Surface before deformation.
 * @param footprint Active tip and vertex corrections.
 */
void PropagateBoundary(const SculptMesh& source, Footprint& footprint);

/**
 * @brief Gather short edges only under the eligible part of the tip.
 * @param source Stroke surface with stable edge ids.
 * @param footprint Spatial candidates and channel policy.
 * @param edges Unique candidate ids retained until the end of this stroke.
 */
void ShortEdges(
    const Surface::Mesh&     source,
    const Footprint&         footprint,
    std::set<Surface::Edge>& edges);

/**
 * @brief Contract an independent set of short edges on a private version.
 * @param source Last accepted preview.
 * @param origin Baseline before any refinements.
 * @param brush Frozen brush settings.
 * @param edges Ordered candidate ids.
 * @return Validated compact mesh or null if nothing can safely change.
 */
[[nodiscard]] std::shared_ptr<Surface::Mesh> Coarsen(
    const Surface::Mesh&           source,
    const Surface::Mesh&           origin,
    const Brush&                   brush,
    const std::set<Surface::Edge>& edges);

}

#endif
