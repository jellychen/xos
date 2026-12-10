/**
 * @file vulkan-surface.cc
 * @brief Wraps an Android native window as a Vulkan surface.
 */

#include "../presentation/vulkan-surface.h"
#include "../../adapter/backend/vulkan/context.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Return the Android Vulkan surface extension.
 * @return Name used when creating the Vulkan instance.
 */
std::span<const char* const> VulkanSurfaceExtensions() noexcept {
    /*
     * The static array keeps the returned span valid for the lifetime of the process.
     */
    static constexpr const char* extensions[]{VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    return extensions;
}

/**
 * @brief Create a Vulkan drawable backed by an Android native window.
 * @param instance Vulkan instance with Android presentation enabled.
 * @param surface Borrowed ANativeWindow owned by the caller.
 * @return New Vulkan surface.
 */
VkSurfaceKHR CreateVulkanSurface(VkInstance instance, const Surface& surface) {
    if (surface.Kind() != SurfaceKind::ANDROID_WINDOW) {
        throw std::invalid_argument("Vulkan presentation on Android requires an ANativeWindow");
    }
    const auto create = reinterpret_cast<PFN_vkCreateAndroidSurfaceKHR>(
        vkGetInstanceProcAddr(instance, "vkCreateAndroidSurfaceKHR"));
    if (!create) {
        throw std::runtime_error("Vulkan could not load vkCreateAndroidSurfaceKHR");
    }
    const VkAndroidSurfaceCreateInfoKHR info{
        .sType  = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
        .window = static_cast<ANativeWindow*>(surface.NativeHandle()),
    };
    VkSurfaceKHR result = VK_NULL_HANDLE;
    CheckVulkan(create(instance, &info, nullptr, &result), "Creating Vulkan Android surface");
    return result;
}

}  // namespace XOS::Nerion::Detail
