/**
 * @file screen-scratch.h
 * @brief Shared Vulkan commands and storage for sequential screen-lighting stages.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SCREEN_SCRATCH_H
#define NXR_RENDER_ADAPTER_VULKAN_SCREEN_SCRATCH_H

#include "frame-slot.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Order the writes and reads of a reusable screen-lighting attachment.
 * @param commands Active command buffer.
 * @param image Scratch or guide image.
 * @param sample True to sample completed color, false before a full overwrite.
 */
void ScreenColorLayout(VkCommandBuffer commands, VkImage image, bool sample);

/**
 * @brief Reuse the gather/filter pair for one reduced extent in submission order.
 * @param context Vulkan device owning the attachments.
 * @param slot Fenced scene resources shared by diffuse and ambient effects.
 * @param extent Reduced physical extent.
 * @return Both scratch destinations with lifetimes held by the frame slot.
 */
[[nodiscard]] std::array<VulkanSceneTarget*, 2>
AcquireScreenScratch(const VulkanContext& context, VulkanFrameSlot& slot, PixelSize extent);

}  // namespace XOS::Nerion::Detail
#endif
