/**
 * @file mesh-instance-block.h
 * @brief Reuse one context-local GLES instance allocation with a CPU copy for comparison.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_MESH_INSTANCE_BLOCK_H
#define NXR_RENDER_ADAPTER_GLES_MESH_INSTANCE_BLOCK_H

#include "gl.h"

#include <cstddef>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Packed bytes and the matching GLES storage from a previous batch.
 */
struct GlesMeshInstanceBlock {
    /**
     * @brief Name in the buffer or texture namespace as selected by the owning store.
     */
    GLuint name_{};

    /**
     * @brief CPU bytes last published as full records or banded compact texture rows.
     */
    std::vector<std::byte> records_;

    /**
     * @brief Number of complete records with matching bytes in both copies.
     */
    std::size_t published_{};

    /**
     * @brief Allocated texture height, or zero for a uniform buffer or unallocated image.
     */
    std::size_t texture_rows_{};

    /**
     * @brief Whether the published data uses the banded compact texture layout.
     */
    bool compact_{};
};

}  // namespace XOS::Nerion::Detail
#endif
