/**
 * @file vulkan-surface.cc
 * @brief Adapts X11 and Wayland objects for Vulkan presentation on Linux.
 */

#include "../vulkan-surface.h"
#include "../context.h"

/*
 * Only these Xlib ABI declarations are needed by vulkan_xlib.h. The application owns
 * and manages the connection, so the renderer does not link Xlib or Wayland libraries.
 */
using Display  = struct _XDisplay;
using Window   = unsigned long;
using VisualID = unsigned long;

#include <vulkan/vulkan_wayland.h>
#include <vulkan/vulkan_xlib.h>

#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief List the Linux Vulkan window protocols selectable by the application.
 * @return Xlib and Wayland Vulkan instance extension names.
 */
std::span<const char* const> VulkanSurfaceExtensions() noexcept {
    /*
     * A compositor session can expose either protocol or both at the same time.
     */
    static constexpr const char* extensions[]{
        VK_KHR_XLIB_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME};
    return extensions;
}

/**
 * @brief Turn a borrowed Linux window into a Vulkan presentation surface.
 * @param instance Vulkan instance with the matching WSI extension enabled.
 * @param surface Borrowed window and its display connection.
 * @return New Vulkan surface owned by the caller.
 */
VkSurfaceKHR CreateVulkanSurface(VkInstance instance, const Surface& surface) {
    VkSurfaceKHR result = VK_NULL_HANDLE;
    switch (surface.Kind()) {
    case SurfaceKind::X11_WINDOW: {
        /*
         * A generic Surface::Borrow cannot supply the pair required by this protocol.
         */
        if (!surface.NativeDisplay() || !surface.X11Window()) {
            throw std::invalid_argument("Use Surface::BorrowX11 for Linux X11 presentation");
        }
        const auto create = reinterpret_cast<PFN_vkCreateXlibSurfaceKHR>(
            vkGetInstanceProcAddr(instance, "vkCreateXlibSurfaceKHR"));
        /*
         * XWayland-only or headless driver environments may omit an extension.
         */
        if (!create) {
            throw std::runtime_error("Vulkan Xlib presentation is unavailable");
        }
        const VkXlibSurfaceCreateInfoKHR info{
            .sType  = VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR,
            .dpy    = static_cast<Display*>(surface.NativeDisplay()),
            .window = surface.X11Window(),
        };
        CheckVulkan(create(instance, &info, nullptr, &result), "Creating Vulkan X11 surface");
        return result;
    }
    case SurfaceKind::WAYLAND_SURFACE: {
        if (!surface.NativeDisplay() || !surface.NativeHandle()) {
            throw std::invalid_argument(
                "Use Surface::BorrowWayland for Linux Wayland presentation");
        }
        const auto create = reinterpret_cast<PFN_vkCreateWaylandSurfaceKHR>(
            vkGetInstanceProcAddr(instance, "vkCreateWaylandSurfaceKHR"));
        /*
         * X11-only driver environments may omit Wayland support.
         */
        if (!create) {
            throw std::runtime_error("Vulkan Wayland presentation is unavailable");
        }
        const VkWaylandSurfaceCreateInfoKHR info{
            .sType   = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR,
            .display = static_cast<wl_display*>(surface.NativeDisplay()),
            .surface = static_cast<wl_surface*>(surface.NativeHandle()),
        };
        CheckVulkan(create(instance, &info, nullptr, &result), "Creating Vulkan Wayland surface");
        return result;
    }
    default: throw std::invalid_argument("Linux presentation requires an X11 or Wayland surface");
    }
}

}  // namespace XOS::Nerion::Detail
