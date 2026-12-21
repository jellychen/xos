/**
 * @file shadow-indices.h
 * @brief Build a reusable index stream for position-only shadow rasterization.
 */

#ifndef NXR_RENDER_ADAPTER_SHADOW_INDICES_H
#define NXR_RENDER_ADAPTER_SHADOW_INDICES_H

#include <cstdint>
#include <vector>

namespace XOS::Nerion {

class Geometry;

namespace Detail {

struct Draw;

/**
 * @brief Check whether a batched depth caster covers the complete triangle index stream.
 * @param draw Caster accepted by the opaque shadow instance path.
 * @return True when the alternate ordering cannot move triangles across a drawn range.
 */
[[nodiscard]] bool CanUseShadowIndices(const Draw& draw) noexcept;

/**
 * @brief Weld position-equivalent vertices and group connected triangles for post-transform reuse.
 * @param geometry Immutable indexed triangle mesh with its original positional Morph deltas.
 * @return Alternate indices referencing the same vertex and Morph buffers, or empty when the
 * estimated reuse does not warrant an allocation.
 * @details Use only for order-independent depth rendering of the full stream.
 */
[[nodiscard]] std::vector<std::uint32_t> MakeShadowIndices(const Geometry& geometry);

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
