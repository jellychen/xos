/**
 * @file trace-node.h
 * @brief Portable threaded BVH node shared by CPU and compute.
 */

#ifndef NXR_RENDER_TRACER_TRACE_NODE_H
#define NXR_RENDER_TRACER_TRACE_NODE_H

#include <glm/vec3.hpp>

#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Depth-first BVH node with an escape index for stackless traversal.
 */
struct alignas(16) TraceNode {
    /**
     * @brief Minimum corner, followed by the node index after this subtree.
     */
    glm::vec3     minimum_;
    std::uint32_t escape_;

    /**
     * @brief Maximum corner, followed by the primitive index at a leaf or the interior sentinel.
     */
    glm::vec3     maximum_;
    std::uint32_t primitive_;
};

static_assert(sizeof(TraceNode) == 32);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_NODE_H
