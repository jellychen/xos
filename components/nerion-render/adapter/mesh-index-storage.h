/**
 * @file mesh-index-storage.h
 * @brief Defines the backend buffer layout for authored mesh indices.
 */

#ifndef NXR_RENDER_ADAPTER_MESH_INDEX_STORAGE_H
#define NXR_RENDER_ADAPTER_MESH_INDEX_STORAGE_H

#include "../scene/geometry.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Determine whether validated triangle indices fit in the shared 16-bit format.
 * @param geometry Immutable geometry and its authored topology.
 * @return True when all referenced vertices are below the native primitive restart value.
 */
[[nodiscard]] inline bool UsesShortMeshIndices(const Geometry& geometry) noexcept {
    // Count is one larger than the maximum possible index. Reserve 0xffff for primitive restart.
    constexpr auto kVertexLimit = std::numeric_limits<std::uint16_t>::max();
    return geometry.Topology() == PrimitiveTopology::TRIANGLES &&
           geometry.Vertices().size() <= kVertexLimit;
}

/**
 * @brief Reserve the original index stream and the padding before auxiliary vertex attributes.
 * @param geometry Immutable geometry whose indices will be uploaded.
 * @return Number of bytes between the primary vertices and the next four-byte aligned stream.
 */
[[nodiscard]] inline std::size_t MeshIndexBytes(const Geometry& geometry) noexcept {
    const auto indices = geometry.Indices();
    if (UsesShortMeshIndices(geometry)) {
        // Skin weights, alternate UVs and colors still start at a four-byte boundary.
        return (indices.size() + indices.size() % 2) * sizeof(std::uint16_t);
    }
    return indices.size_bytes();
}

/**
 * @brief Store authored indices in their native-width representation without reordering them.
 * @param geometry Immutable geometry whose indices are already validated.
 * @param destination Byte-addressable storage of at least MeshIndexBytes(geometry) bytes.
 */
inline void WriteMeshIndices(const Geometry& geometry, void* destination) noexcept {
    const auto indices = geometry.Indices();
    if (indices.empty()) {
        return;
    }
    if (!UsesShortMeshIndices(geometry)) {
        std::memcpy(destination, indices.data(), indices.size_bytes());
        return;
    }
    auto* bytes = static_cast<std::byte*>(destination);
    for (const auto index : indices) {
        const auto element = static_cast<std::uint16_t>(index);
        std::memcpy(bytes, &element, sizeof(element));
        bytes += sizeof(element);
    }
    if (indices.size() % 2 != 0) {
        // Initialize the alignment gap even when the backend uploads it in the same buffer copy.
        std::memset(bytes, 0, sizeof(std::uint16_t));
    }
}

}  // namespace XOS::Nerion::Detail
#endif
