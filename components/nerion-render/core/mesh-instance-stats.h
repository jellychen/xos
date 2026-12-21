/**
 * @file mesh-instance-stats.h
 * @brief Native draw-command counters for rendered InstancedMesh objects.
 */

#ifndef NXR_RENDER_CORE_MESH_INSTANCE_STATS_H
#define NXR_RENDER_CORE_MESH_INSTANCE_STATS_H

#include <cstddef>

namespace XOS::Nerion {

/**
 * @brief Counts submissions and placements in scene color passes, including repeated samples.
 */
struct MeshInstanceStats {
    /**
     * @brief Placements submitted from InstancedMesh objects after camera culling.
     */
    std::size_t placements_{};

    /**
     * @brief Native draw commands used for those placements, including individual fallback draws.
     */
    std::size_t draw_calls_{};

    /**
     * @brief Bytes uploaded or rewritten in native placement streams during this submission.
     * @details Includes shared bases stored in the placement stream. Per-command constants,
     * geometry, materials and separate Morph influence buffers have their own transfers.
     */
    std::size_t uploaded_bytes_{};

    /**
     * @brief Bytes matched to valid GPU placement storage during native batch preparation.
     */
    std::size_t reused_bytes_{};
};

}  // namespace XOS::Nerion
#endif
