/**
 * @file mesh-buffer.h
 * @brief GPU-local raster geometry with optional immutable skin and morph streams.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_MESH_BUFFER_H
#define NXR_RENDER_ADAPTER_D3D12_MESH_BUFFER_H

#include "graphics.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Own the immutable mesh streams retained until the draw's fence.
 */
struct MeshBuffer {
    /**
     * @brief GPU-local mesh data or packed point and Gaussian records.
     */
    ComPtr<ID3D12Resource> resource_;

    /**
     * @brief Cached view into the mesh allocation, empty for sequential vertices.
     */
    D3D12_INDEX_BUFFER_VIEW index_view_{};

    /**
     * @brief Optional device-local edge list and its input-assembler view.
     */
    ComPtr<ID3D12Resource>  edges_;
    D3D12_INDEX_BUFFER_VIEW edge_view_{};

    /**
     * @brief Optional depth-only index allocation and its input-assembler view.
     */
    ComPtr<ID3D12Resource>  shadow_indices_;
    D3D12_INDEX_BUFFER_VIEW shadow_view_{};

    /**
     * @brief Remember attempted construction, including meshes with insufficient vertex reuse.
     */
    bool shadow_indices_checked_{};

    /**
     * @brief Byte offsets of optional UV, joint influence and Morph streams.
     * @details Streams read through raw shader views are aligned to 16 bytes.
     */
    UINT64 uv_offset_{};
    UINT64 skin_offset_{};
    UINT64 morph_offset_{};
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
