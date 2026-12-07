/**
 * @file mesh-instance-stats.h
 * @brief Native draw-command counters for rendered InstancedMesh objects.
 */

#ifndef NXR_CORE_MESH_INSTANCE_STATS_H
#define NXR_CORE_MESH_INSTANCE_STATS_H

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
};

}  // namespace XOS::Nerion
#endif
