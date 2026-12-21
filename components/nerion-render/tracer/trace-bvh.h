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

#include <span>
#include <vector>

namespace XOS::Nerion::Detail {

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

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_BVH_H
