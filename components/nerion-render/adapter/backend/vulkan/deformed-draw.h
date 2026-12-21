/**
 * @file deformed-draw.h
 * @brief Vulkan bindings that keep one draw's deformation resources alive through its fence.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_DEFORMED_DRAW_H
#define NXR_RENDER_ADAPTER_VULKAN_DEFORMED_DRAW_H

#include "buffer.h"

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Store the native bindings for a morph or skin draw in one frame slot.
 */
struct VulkanDeformedDraw {
    /**
     * @brief Native delta and joint streams retained by the descriptor's first pose.
     */
    std::shared_ptr<VulkanBuffer> streams_;

    /**
     * @brief Geometry and pose descriptor. Empty for undeformed draws.
     */
    VkDescriptorSet descriptor_{};

    /**
     * @brief Slot-local index of the descriptor shared by compatible mesh poses.
     */
    std::size_t binding_index_{};

    /**
     * @brief Whether this pose retains and binds the input streams for its descriptor.
     */
    bool binds_streams_{};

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
