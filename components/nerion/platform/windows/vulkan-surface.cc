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
const char* VulkanSurfaceExtension() noexcept {
    return VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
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
    const VkWin32SurfaceCreateInfoKHR info{
        .sType     = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,
        .hinstance = GetModuleHandleW(nullptr),
        .hwnd      = static_cast<HWND>(surface.NativeHandle()),
    };
    VkSurfaceKHR result = VK_NULL_HANDLE;
    CheckVulkan(create(instance, &info, nullptr, &result), "Creating Vulkan Win32 surface");
    return result;
}

}  // namespace XOS::Nerion::Detail
