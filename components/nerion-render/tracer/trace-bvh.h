/**
 * @file trace-bvh.h
 * @brief Build and traverse the shared triangle BVH.
 */

#ifndef NXR_RENDER_TRACER_TRACE_BVH_H
#define NXR_RENDER_TRACER_TRACE_BVH_H

#include "trace-cancellation.h"
#include "trace-hit.h"
#include "trace-node.h"
#include "trace-primitive.h"
#include "trace-ray.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

struct TraceScene;

/**
 * @brief Number of local intersections retained for each Bevel disk sample.
 */
inline constexpr unsigned kTraceBevelCapacity = 4;

/**
 * @brief Sample all intersections of a sphere chord with the receiver's object placement.
 * @param nodes Immutable hierarchy of the captured scene.
 * @param scene Frozen geometry, draw groups and instance indices.
 * @param ray Chord with an inclusive interval in world units.
 * @param source Triangle defining the placement, itself eligible for sampling.
 * @param state Reservoir random state carried across the disk samples of one query.
 * @param retained Fixed storage for at most four uniformly selected crossings.
 * @return Total number of distinct crossings observed before reservoir reduction.
 */
[[nodiscard]] unsigned TraceBevelHits(
    std::span<const TraceNode>               nodes,
    const TraceScene&                        scene,
    const TraceRay&                          ray,
    std::uint32_t                            source,
    std::uint32_t&                           state,
    std::span<TraceHit, kTraceBevelCapacity> retained) noexcept;

/**
 * @brief Reconstruct a primary hit without the shared-edge coverage offset.
 * @param triangle Triangle selected by the visibility query.
 * @param ray Unbiased primary sample.
 * @param hit Replaced only if the same triangle contains the sample.
 * @return True if the unbiased intersection is inside the camera interval.
 */
[[nodiscard]] bool
RefineTraceHit(const TracePrimitive& triangle, const TraceRay& ray, TraceHit& hit) noexcept;

/**
 * @brief Build a depth-first tree over primitive bounds.
 * @param primitives World-space triangles in stable submission order.
 * @param stop Cancellation token checked during construction.
 * @return Linear nodes with forward escape links, or an empty array for empty or cancelled input.
 */
[[nodiscard]] std::vector<TraceNode> BuildTraceBvh(
    std::span<const TracePrimitive> primitives,
    TraceStopToken                  stop);

/**
 * @brief Look up the nearest triangle within the ray interval.
 * @param nodes BVH in depth-first order.
 * @param primitives Triangles indexed by the leaves.
 * @param ray Normalized world-space query.
 * @return Closest hit, or a miss record.
 */
[[nodiscard]] TraceHit TraceClosest(
    std::span<const TraceNode>      nodes,
    std::span<const TracePrimitive> primitives,
    const TraceRay&                 ray) noexcept;

/**
 * @brief Test opaque geometric visibility from one accepted surface point.
 * @param nodes Borrowed depth-first BVH of the captured scene.
 * @param scene Triangle stream and immutable object placement identifiers.
 * @param ray Finite world-space interval to probe.
 * @param source Triangle at the shading point, excluded from traversal.
 * @param local Restrict blockers to the source mesh placement across all material groups.
 * @return True on the first eligible blocking triangle.
 */
[[nodiscard]] bool TraceOccluded(
    std::span<const TraceNode> nodes,
    const TraceScene&          scene,
    const TraceRay&            ray,
    std::uint32_t              source,
    bool                       local) noexcept;

/**
 * @brief Query the nearest geometric surface over an inclusive material ray interval.
 * @param nodes Frozen CPU hierarchy for the shading endpoint.
 * @param scene Captured triangles, object identifiers and per-face draw assignments.
 * @param ray World-space input with an unnormalized direction and bounds in ray parameters.
 * @param source Primitive owning the endpoint, including when the origin was overridden.
 * @param onlyLocal Restrict the search to the source placement across all material groups.
 * @param excludeSource Skip the source primitive for a query at the original shading point.
 * @param selfHit Receives true only when the nearest hit belongs to the source placement.
 * @return Closest crossing or a miss record when no eligible triangle intersects the ray.
 */
[[nodiscard]] TraceHit TraceRaycastHit(
    std::span<const TraceNode> nodes,
    const TraceScene&          scene,
    const TraceRay&            ray,
    std::uint32_t              source,
    bool                       onlyLocal,
    bool                       excludeSource,
    bool&                      selfHit) noexcept;

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_BVH_H
