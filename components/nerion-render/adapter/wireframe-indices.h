/**
 * @file wireframe-indices.h
 * @brief Expands triangle connectivity into a shared edge order for the native devices.
 */

#ifndef NXR_RENDER_ADAPTER_WIREFRAME_INDICES_H
#define NXR_RENDER_ADAPTER_WIREFRAME_INDICES_H

#include "../scene/geometry.h"

#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Generate the three oriented edges of each triangle using the original vertex streams.
 * @param geometry Triangle geometry with a validated indexed or sequential vertex order.
 * @return Index data ready for a device-local cache. Shared edges retain both submissions.
 * @throws std::length_error If the edge count would exceed the common native draw limit.
 */
[[nodiscard]] inline std::vector<std::uint32_t> MakeWireframeIndices(const Geometry& geometry) {
    const auto indices = geometry.Indices();
    const auto count   = indices.empty() ? geometry.Vertices().size() : indices.size();
    if (count > static_cast<std::size_t>(std::numeric_limits<int>::max()) / 2) {
        throw std::length_error("Wireframe index count exceeds the native draw range");
    }
    std::vector<std::uint32_t> edges;
    edges.reserve(2 * count);
    // Keep triangle order and repeated edges to preserve translucent edge accumulation.
    const auto vertex = [&](std::size_t index) {
        return indices.empty() ? static_cast<std::uint32_t>(index) : indices[index];
    };
    for (std::size_t index = 0; index < count; index += 3) {
        const auto a = vertex(index);
        const auto b = vertex(index + 1);
        const auto c = vertex(index + 2);
        edges.insert(edges.end(), {a, b, b, c, c, a});
    }
    return edges;
}

}  // namespace XOS::Nerion::Detail
#endif
