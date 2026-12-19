/**
 * @file operations.h
 * @brief Dispatch points for the three kinds of sculpting edits.
 */

#ifndef TS_SCULPTER_BRUSHES_OPERATIONS_H
#define TS_SCULPTER_BRUSHES_OPERATIONS_H

#include "sculpter/footprint.h"

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Applies a geometry brush and validates every incident polygon before publication.
 * @param target COW candidate initially identical to the source.
 * @param source Immutable version sampled by the brush.
 * @param start Version retained at the start of the stroke.
 * @param origin Initial reference for displacement brushes.
 * @param footprint Reusable measurements and per-vertex displacements.
 * @return True when at least one point moved and the entire affected patch is valid.
 */
[[nodiscard]] bool Deform(
    Surface::Mesh&       target,
    const Surface::Mesh& source,
    const Surface::Mesh& start,
    const Surface::Mesh& origin,
    Footprint&           footprint);

/**
 * @brief Applies a mask, face-group or vertex paint operation to a private candidate.
 * @param target Version receiving new attributes.
 * @param source Immutable neighborhood samples.
 * @param footprint Reflected and masked brush weights.
 * @return True only after a value actually changed.
 */
[[nodiscard]] bool
Paint(Surface::Mesh& target, const Surface::Mesh& source, const Footprint& footprint);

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
 */
void SolveCloth(const Surface::Mesh& source, Footprint& footprint);

}

#endif
