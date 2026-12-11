/**
 * @file mesh-buffer.h
 * @brief GPU-local raster geometry with optional immutable skin and morph streams.
 */

#ifndef NXR_ADAPTER_D3D12_MESH_BUFFER_H
#define NXR_ADAPTER_D3D12_MESH_BUFFER_H

#include "graphics.h"

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Borrow offsets into one allocation retained until the draw's fence.
 */
struct MeshBuffer {
    /**
     * @brief GPU-local mesh data or packed point and Gaussian records.
     */
    ComPtr<ID3D12Resource> resource_;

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
