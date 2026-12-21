/**
 * @file trace-hit.h
 * @brief Portable closest-hit result.
 */

#ifndef NXR_RENDER_TRACER_TRACE_HIT_H
#define NXR_RENDER_TRACER_TRACE_HIT_H

#include <cstdint>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Intersection distance, barycentrics of vertices 1 and 2, and primitive index.
 */
struct alignas(16) TraceHit {
    /**
     * @brief Ray distance in world units and two barycentric coordinates.
     */
    float distance_{}, u_{}, v_{};

    /**
     * @brief Primitive index in submission order, or miss_.
     */
    std::uint32_t triangle_{miss_};

    /**
     * @brief Missing primitive sentinel shared by native and software queries.
     */
    static constexpr std::uint32_t miss_ = std::numeric_limits<std::uint32_t>::max();
};

static_assert(sizeof(TraceHit) == 16);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_TRACER_TRACE_HIT_H
