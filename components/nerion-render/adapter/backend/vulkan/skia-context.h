/**
 * @file skia-context.h
 * @brief Creates Skia on the same Vulkan device and queue as the renderer.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SKIA_CONTEXT_H
#define NXR_RENDER_ADAPTER_VULKAN_SKIA_CONTEXT_H

#include "../../pass/skia-pass.h"
#include "scene-target.h"

#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Share a Vulkan device and graphics queue with Ganesh.
 */
[[nodiscard]] sk_sp<GrDirectContext> CreateVulkanSkiaContext(const VulkanContext& context);

/**
 * @brief Paint and transition the borrowed Vulkan color image for fragment sampling.
 */
void PaintVulkanSkia(
    GrDirectContext&         skia,
    const VulkanContext&     context,
    const VulkanSceneTarget& target,
    const SkiaPass&          pass,
    VkImageLayout            previous);

}  // namespace XOS::Nerion::Detail
#endif
