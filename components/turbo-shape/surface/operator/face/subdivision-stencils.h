/**
 * @file subdivision-stencils.h
 * @brief Shared stencil data for one uniform semi-sharp refinement level.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_SUBDIVISION_STENCILS_H
#define TS_SURFACE_OPERATOR_FACE_SUBDIVISION_STENCILS_H

#include "weighted-subdivision.h"

#include <span>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Sharpness measured in refinement levels, with ten reserved for permanent creases.
 */
inline constexpr Scalar kPermanentCrease = 10;

/**
 * @brief Checks the scalar domain before any point moves.
 * @param value User or property value in levels.
 * @return True for finite sharpness in the supported interval.
 */
[[nodiscard]] inline bool ValidSharpness(Scalar value) noexcept {
    return value >= 0 && value <= kPermanentCrease;
}

/**
 * @brief Computes the next uniform crease value for a retained point or child edge.
 * @param value Validated parent sharpness.
 * @return Remaining sharpness after one refinement step.
 */
[[nodiscard]] inline Scalar NextSharpness(Scalar value) noexcept {
    return value == kPermanentCrease ? value : value > 1 ? value - 1 : 0;
}

/**
 * @brief Samples a read-only cage and writes disjoint position pages of its private child.
 * @param source Validated parent cage retained until the level is complete.
 * @param child COW candidate with matching input slots.
 * @param boundary Interpolation policy for open cages.
 * @param centers Face point scratch indexed by parent face slot.
 * @param midpoints Edge point scratch indexed by parent edge slot.
 */
void EvaluateStencils(
    const Mesh&                  source,
    Mesh&                        child,
    FaceOps::SubdivisionBoundary boundary,
    std::span<Point>             centers,
    std::span<Point>             midpoints);

/**
 * @brief Builds one level while preserving original slots and face-varying channels.
 * @param source Inspected control cage.
 * @param boundary Interpolation policy for open contours.
 * @param corners Number of occupied halfedges in the source.
 * @return Private candidate to be inspected by the caller.
 */
[[nodiscard]] std::shared_ptr<Mesh>
RefineCage(const Mesh& source, FaceOps::SubdivisionBoundary boundary, size_t corners);

}

#endif
