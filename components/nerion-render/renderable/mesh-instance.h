/**
 * @file mesh-instance.h
 * @brief Local transform and RGB modulation for one instance of shared mesh geometry.
 */

#ifndef NXR_RENDER_RENDERABLE_MESH_INSTANCE_H
#define NXR_RENDER_RENDERABLE_MESH_INSTANCE_H

#include "../core/vec3.h"

#include <array>

namespace XOS::Nerion {

/**
 * @brief One local instance in an InstancedMesh, with identity and white as defaults.
 */
struct MeshInstance {
    /**
     * @brief Column-major affine matrix composed after the owning node's world transform.
     */
    std::array<float, 16> matrix_{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    /**
     * @brief Linear RGB multiplier on material and vertex color, without changing coverage.
     */
    Vec3 color_{1, 1, 1};
};

}  // namespace XOS::Nerion
#endif
