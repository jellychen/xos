/**
 * @file vulkan-surface.cc
 * @brief Supplies the window-system hooks when Vulkan is built for offscreen rendering only.
 */

#include "../presentation/vulkan-surface.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Report that the instance does not need a window-system extension.
 * @return Empty extension list for offscreen Vulkan.
 */
std::span<const char* const> VulkanSurfaceExtensions() noexcept {
    return {};
}

/**
 * @brief Reject a native surface request in a headless Vulkan build.
 * @param instance Vulkan instance without window-system extensions.
 * @param surface Native handle supplied by the host.
 * @throws std::runtime_error When a host requests presentation.
 */
VkSurfaceKHR CreateVulkanSurface([[maybe_unused]] VkInstance instance,
                                 [[maybe_unused]] const Surface& surface) {
    throw std::runtime_error("This Vulkan build supports offscreen rendering only");
}

}  // namespace XOS::Nerion::Detail
