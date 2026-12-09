/**
 * @file vulkan-surface.h
 * @brief Native window-system hooks used by the shared Vulkan context.
 */

#ifndef NXR_PLATFORM_PRESENTATION_VULKAN_SURFACE_H
#define NXR_PLATFORM_PRESENTATION_VULKAN_SURFACE_H

#include "../surface.h"

#include <vulkan/vulkan_core.h>

namespace XOS::Nerion::Detail {

/**
 * @brief Identify the instance extension used by this system's window adapter.
 * @return Extension name, or null on builds with offscreen Vulkan only.
 */
[[nodiscard]] const char* VulkanSurfaceExtension() noexcept;

/**
 * @brief Create the platform surface for a validated host handle.
 * @param instance Vulkan instance with the native window-system extension enabled.
 * @param surface Borrowed native handle, kept alive by the renderer's surface owner.
 * @return Surface owned by the Vulkan context's caller.
 * @throws std::invalid_argument If the host handle belongs to another system.
 * @throws std::runtime_error If the native Vulkan entry point or surface is unavailable.
 */
[[nodiscard]] VkSurfaceKHR CreateVulkanSurface(VkInstance instance, const Surface& surface);

}  // namespace XOS::Nerion::Detail
#endif
