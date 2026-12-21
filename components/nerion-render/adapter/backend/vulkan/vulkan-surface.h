/**
 * @file vulkan-surface.h
 * @brief Native window-system hooks used by the shared Vulkan context.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_VULKAN_SURFACE_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_VULKAN_SURFACE_H

#include "../../../platform/surface.h"

#include <span>

#include <vulkan/vulkan_core.h>

namespace XOS::Nerion::Detail {

/**
 * @brief List the instance extensions used by the available window adapters.
 * @return Candidate platform extensions, empty on offscreen-only builds.
 */
[[nodiscard]] std::span<const char* const> VulkanSurfaceExtensions() noexcept;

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
