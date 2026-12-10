/**
 * @file vulkan-surface.cc
 * @brief Wraps a Windows HWND as a Vulkan surface.
 */

// Include Win32 SDK types only in the Windows adapter.
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif

#include "../presentation/vulkan-surface.h"
#include "../../adapter/backend/vulkan/context.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Return the Windows Vulkan surface extension.
 * @return Name used when creating the Vulkan instance.
 */
std::span<const char* const> VulkanSurfaceExtensions() noexcept {
    /*
     * The static array keeps the returned span valid for the lifetime of the process.
     */
    static constexpr const char* extensions[]{VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    return extensions;
}

/**
 * @brief Create a Vulkan drawable backed by the application's Windows window.
 * @param instance Vulkan instance with Win32 presentation enabled.
 * @param surface Borrowed HWND owned by the caller.
 * @return New Vulkan surface.
 */
VkSurfaceKHR CreateVulkanSurface(VkInstance instance, const Surface& surface) {
    if (surface.Kind() != SurfaceKind::WIN32_WINDOW) {
        throw std::invalid_argument("Vulkan presentation on Windows requires an HWND");
    }
    const auto create = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(
        vkGetInstanceProcAddr(instance, "vkCreateWin32SurfaceKHR"));
    if (!create) {
        throw std::runtime_error("Vulkan could not load vkCreateWin32SurfaceKHR");
    }

    /*
     * A component DLL can register its own window class in a host executable.
     */
    const auto window = static_cast<HWND>(surface.NativeHandle());
    const VkWin32SurfaceCreateInfoKHR info{
        .sType     = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(window, GWLP_HINSTANCE)),
        .hwnd      = window,
    };
    VkSurfaceKHR result = VK_NULL_HANDLE;
    CheckVulkan(create(instance, &info, nullptr, &result), "Creating Vulkan Win32 surface");
    return result;
}

}  // namespace XOS::Nerion::Detail
