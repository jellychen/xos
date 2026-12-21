/**
 * @file vulkan-renderer.h
 * @brief Creates a native Win32 Vulkan window renderer.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_VULKAN_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_VULKAN_RENDERER_H

#if defined(NXR_UI_VULKAN)

#include "win32-gpu-renderer.h"

namespace XOS::UI::Detail {

/**
 * @brief Create a native Vulkan swap chain on an isolated Win32 child.
 * @param window Borrowed host HWND.
 * @param layered Whether the driver must support premultiplied window alpha.
 * @return Owned Vulkan renderer, or empty when the hardware or surface is unsupported.
 */
[[nodiscard]] std::unique_ptr<Win32GpuRenderer> CreateVulkanRenderer(HWND window, bool layered);

}

#endif
#endif
