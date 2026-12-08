/**
 * @file vulkan-surfaces.cc
 * @brief Creates Vulkan WSI surfaces on the existing Linux X11 and Wayland connections.
 */

#include "vulkan-surfaces.h"

#if defined(NXR_UI_VULKAN)
#include <vulkan/vulkan_wayland.h>
#include <vulkan/vulkan_xcb.h>

namespace XOS::UI::Detail {

/**
 * @brief Borrow the XCB drawable for the lifetime of the Vulkan presenter.
 * @param connection X11 desktop connection.
 * @param drawable Window XID.
 * @param alpha Whether this window requires a premultiplied transport.
 * @return Native Vulkan presenter or empty on failure.
 */
std::unique_ptr<VulkanSwapchain>
CreateX11Vulkan(xcb_connection_t* connection, xcb_window_t drawable, bool alpha) {
    const auto create = [connection, drawable](VkInstance instance, PFN_vkGetInstanceProcAddr get) {
        const auto createSurface =
            reinterpret_cast<PFN_vkCreateXcbSurfaceKHR>(get(instance, "vkCreateXcbSurfaceKHR"));
        VkXcbSurfaceCreateInfoKHR info{};
        info.sType           = VK_STRUCTURE_TYPE_XCB_SURFACE_CREATE_INFO_KHR;
        info.connection      = connection;
        info.window          = drawable;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!createSurface || createSurface(instance, &info, nullptr, &surface) != VK_SUCCESS) {
            surface = VK_NULL_HANDLE;
        }
        return surface;
    };
    auto chain =
        std::make_unique<VulkanSwapchain>(VK_KHR_XCB_SURFACE_EXTENSION_NAME, create, alpha);
    return chain->IsValid() ? std::move(chain) : nullptr;
}

/**
 * @brief Present directly to the same Wayland surface that owns configure and frame callbacks.
 * @param display Wayland desktop connection.
 * @param drawable Configured window surface.
 * @param alpha Whether this window requires a premultiplied transport.
 * @return Native Vulkan presenter or empty on failure.
 */
std::unique_ptr<VulkanSwapchain>
CreateWaylandVulkan(wl_display* display, wl_surface* drawable, bool alpha) {
    const auto create = [display, drawable](VkInstance instance, PFN_vkGetInstanceProcAddr get) {
        const auto createSurface = reinterpret_cast<PFN_vkCreateWaylandSurfaceKHR>(
            get(instance, "vkCreateWaylandSurfaceKHR"));
        VkWaylandSurfaceCreateInfoKHR info{};
        info.sType           = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR;
        info.display         = display;
        info.surface         = drawable;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        if (!createSurface || createSurface(instance, &info, nullptr, &surface) != VK_SUCCESS) {
            surface = VK_NULL_HANDLE;
        }
        return surface;
    };
    auto chain =
        std::make_unique<VulkanSwapchain>(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME, create, alpha);
    return chain->IsValid() ? std::move(chain) : nullptr;
}

}
#endif
