/**
 * @file vertex-bytes.h
 * @brief Selects the primary immutable vertex or instance stream for a device upload.
 */

#ifndef NXR_RENDER_ADAPTER_VERTEX_BYTES_H
#define NXR_RENDER_ADAPTER_VERTEX_BYTES_H

#include "../scene/geometry.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Borrow source bytes in the exact order expected by native draw layouts.
 * @param geometry Source whose lifetime must cover the buffer upload.
 * @return Packed Gaussian, wide line, point or interleaved mesh records.
 */
[[nodiscard]] inline std::span<const std::byte> VertexBytes(const Geometry& geometry) noexcept {
    if (!geometry.GaussianInstances().empty()) {
        return std::as_bytes(geometry.GaussianInstances());
    }
    if (!geometry.WideLineSegments().empty()) {
        return std::as_bytes(geometry.WideLineSegments());
    }
    return geometry.PointVertices().empty() ? std::as_bytes(geometry.Vertices())
                                            : std::as_bytes(geometry.PointVertices());
}

}  // namespace XOS::Nerion::Detail
#endif
