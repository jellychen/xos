/**
 * @file ray-projection.h
 * @brief Record projected triangle tests and analytic reverse sweeps.
 */

#ifndef PARALLIX_CORE_NODES_RAY_PROJECTION_H
#define PARALLIX_CORE_NODES_RAY_PROJECTION_H

#include "vector.h"

#include <array>
#include <functional>
#include <vector>

namespace XOS::Parallix::Detail {

/**
 * @brief Cache one non-normalized ray's dominant-axis projection for a leaf walk.
 */
struct RayProjection {
    /**
     * @brief First axis of greatest absolute magnitude, numbered from zero.
     */
    Value axis_;

    /**
     * @brief Swap transverse axes when the signed dominant component is negative.
     */
    Value reverse_;

    /**
     * @brief Direction in transverse and dominant order.
     */
    Vector3 direction_;

    /**
     * @brief Two shear slopes followed by the reciprocal dominant coordinate.
     */
    Vector3 scale_;
};

/**
 * @brief Choose the first maximum magnitude axis and cache direction ratios once per ray.
 * @param direction Non-normalized mesh-space ray direction.
 * @return A projection reusable across all leaf candidates.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
[[nodiscard]] RayProjection ProjectRay(const Vector3& direction);

/**
 * @brief Invoke a mesh query visitor for a forward intersection.
 * @param frame Precomputed ray permutation and shear factors.
 * @param start Ray origin in mesh space.
 * @param vertices Winding-ordered triangle positions.
 * @param visit Receives distance, first and second vertex weights, and signed determinant.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
void IntersectFace(
    const RayProjection&                                   frame,
    const Vector3&                                         start,
    const std::array<Vector3, 3>&                          vertices,
    const std::function<void(Value, Value, Value, Value)>& visit);

/**
 * @brief Pull back distance and barycentric seeds through the selected triangle only.
 * @param start Original ray origin.
 * @param direction Original non-normalized direction.
 * @param vertices Load the winning face inside the successful branch only.
 * @param hit Successful forward result, including clipping.
 * @param seed Packed result cotangents, beginning with distance and two vertex weights.
 * @return Origin and direction contributions in mesh coordinates.
 * @throws std::logic_error For incompatible nodes or recording scope.
 */
[[nodiscard]] std::vector<Value> RayDerivatives(
    const Vector3&                                 start,
    const Vector3&                                 direction,
    const std::function<std::array<Vector3, 3>()>& vertices,
    Value                                          hit,
    Value                                          seed);

}  // namespace XOS::Parallix::Detail

#endif
