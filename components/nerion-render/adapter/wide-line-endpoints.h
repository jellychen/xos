/**
 * @file wide-line-endpoints.h
 * @brief Compact GPU vertex stream for independent solid screen-space strokes.
 */

#ifndef NXR_RENDER_ADAPTER_WIDE_LINE_ENDPOINTS_H
#define NXR_RENDER_ADAPTER_WIDE_LINE_ENDPOINTS_H

#include "../renderable/line-segment.h"

#include <cstddef>
#include <cstring>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Positions read by the two-attribute analytic quad vertex shader.
 */
struct WideLineEndpoints {
    /**
     * @brief Local-space position of the first endpoint.
     */
    Vec3 start_;

    /**
     * @brief Local-space position of the second endpoint.
     */
    Vec3 end_;
};

static_assert(sizeof(WideLineEndpoints) == 6 * sizeof(float));
static_assert(offsetof(LineSegment, start_) == offsetof(WideLineEndpoints, start_));
static_assert(offsetof(LineSegment, end_) == offsetof(WideLineEndpoints, end_));

/**
 * @brief Copy only the positions, retaining the source instance order for range draws.
 * @param segments Full authored segments used by fallback materials.
 * @param destination Writable GPU upload storage of at least six floats per segment.
 */
inline void WriteWideLineEndpoints(
    std::span<const LineSegment> segments,
    std::span<std::byte>         destination) noexcept {
    auto* next = destination.data();
    for (const auto& segment : segments) {
        // The two positions form the layout-checked prefix of the full instance.
        std::memcpy(next, &segment, sizeof(WideLineEndpoints));
        next += sizeof(WideLineEndpoints);
    }
}

}  // namespace XOS::Nerion::Detail
#endif
