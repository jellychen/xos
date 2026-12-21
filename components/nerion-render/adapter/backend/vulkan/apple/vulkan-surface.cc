/**
 * @file vulkan-surface.cc
 * @brief Wraps a CAMetalLayer as a Vulkan surface on macOS and iOS.
 */

#include "../vulkan-surface.h"
#include "../context.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Return the shared macOS and iOS Metal surface extension.
 * @return Name used when creating the Vulkan instance.
 */
std::span<const char* const> VulkanSurfaceExtensions() noexcept {
    /*
     * The static array keeps the returned span valid for the lifetime of the process.
     */
    static constexpr const char* extensions[]{VK_EXT_METAL_SURFACE_EXTENSION_NAME};
    return extensions;
}

/**
 * @brief Create a Vulkan drawable backed by the application's Metal layer.
 * @param instance Vulkan instance with Metal presentation enabled.
 * @param surface Borrowed CAMetalLayer retained by the caller.
 * @return New Vulkan surface.
 * @throws std::invalid_argument If the surface is not a Metal layer.
 * @throws std::runtime_error If Metal presentation is unavailable or creation fails.
 */
VkSurfaceKHR CreateVulkanSurface(VkInstance instance, const Surface& surface) {
    if (surface.Kind() != SurfaceKind::APPLE_LAYER) {
        throw std::invalid_argument("Vulkan presentation on Apple requires a CAMetalLayer");
    }
    const auto create = reinterpret_cast<PFN_vkCreateMetalSurfaceEXT>(
        vkGetInstanceProcAddr(instance, "vkCreateMetalSurfaceEXT"));
    if (!create) {
        throw std::runtime_error("Vulkan could not load vkCreateMetalSurfaceEXT");
    }
    const VkMetalSurfaceCreateInfoEXT info{
        .sType  = VK_STRUCTURE_TYPE_METAL_SURFACE_CREATE_INFO_EXT,
        .pLayer = static_cast<CAMetalLayer*>(surface.NativeHandle()),
    };
    VkSurfaceKHR result = VK_NULL_HANDLE;
    CheckVulkan(create(instance, &info, nullptr, &result), "Creating Vulkan Metal surface");
    return result;
}

}  // namespace XOS::Nerion::Detail
