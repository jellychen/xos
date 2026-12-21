/**
 * @file mesh-push.h
 * @brief Matches the Vulkan basic graphics pipeline's push-constant layout.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_MESH_PUSH_H
#define NXR_RENDER_ADAPTER_VULKAN_MESH_PUSH_H

#include "../../../core/color.h"
#include "../../../core/matrix.h"
#include "../../texture-uv.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Data sent to both basic mesh shader stages.
 */
struct VulkanMeshPush {
    /**
     * @brief Local-to-clip transform with zero-to-one depth.
     */
    Matrix transform_;

    /**
     * @brief Straight Alpha base tint, premultiplied in the fragment shader.
     */
    Color tint_;

    /**
     * @brief Skin and morph buffer offsets for the deformed vertex variant.
     */
    std::array<std::uint32_t, 4> deformation_{};

    /**
     * @brief Base UV and unlit coverage threshold packed into the vertex and fragment push block.
     */
    TextureUv base_uv_{};
};

static_assert(
    offsetof(VulkanMeshPush, deformation_) == 80 && offsetof(VulkanMeshPush, base_uv_) == 96 &&
    sizeof(VulkanMeshPush) == 128);

}  // namespace XOS::Nerion::Detail
#endif
