/**
 * @file deformed-draw.h
 * @brief Vulkan bindings that keep one draw's deformation resources alive through its fence.
 */

#ifndef NXR_ADAPTER_VULKAN_DEFORMED_DRAW_H
#define NXR_ADAPTER_VULKAN_DEFORMED_DRAW_H

#include "buffer.h"

#include <array>
#include <memory>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Store the native bindings for a morph or skin draw in one frame slot.
 */
struct VulkanDeformedDraw {
    /**
     * @brief GPU-owned delta and joint streams retained until recorded commands complete.
     */
    std::shared_ptr<VulkanBuffer> streams_;

    /**
     * @brief Geometry and pose descriptor. Empty for undeformed draws.
     */
    VkDescriptorSet descriptor_{};

    /**
     * @brief Geometry skin, pose palette and morph offsets, followed by active morph count.
     */
    std::array<std::uint32_t, 4> offsets_{};

    /**
     * @brief First pose packet responsible for copying its shared joint palette.
     */
    bool uploads_palette_{};

    /**
     * @brief Earlier packet that prepares this exact geometry and pose, when shared.
     */
    std::optional<std::size_t> pose_source_;
};

}  // namespace XOS::Nerion::Detail
#endif
