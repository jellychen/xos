/**
 * @file vulkan-surfaces.h
 * @brief Connects native Linux window surfaces to Skia Vulkan presentation.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_VULKAN_SURFACES_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_VULKAN_SURFACES_H

#if defined(NXR_UI_VULKAN)

#include "backend/platform/vulkan-swapchain.h"

#include <xcb/xcb.h>

struct wl_display;
struct wl_surface;

namespace XOS::UI::Detail {

/**
 * @brief Try direct Vulkan presentation to an XCB window.
 * @param connection Borrowed XCB connection.
 * @param drawable Live X11 window.
 * @param alpha True to require native premultiplied alpha.
 * @return Initialized hardware swap chain or empty on failure.
 */
[[nodiscard]] std::unique_ptr<VulkanSwapchain>
CreateX11Vulkan(xcb_connection_t* connection, xcb_window_t drawable, bool alpha);

/**
 * @brief Try direct Vulkan presentation to a configured Wayland surface.
 * @param display Borrowed Wayland compositor connection.
 * @param drawable Live Wayland surface.
 * @param alpha True to require native premultiplied alpha.
 * @return Initialized hardware swap chain or empty on failure.
 */
[[nodiscard]] std::unique_ptr<VulkanSwapchain>
CreateWaylandVulkan(wl_display* display, wl_surface* drawable, bool alpha);

}

#endif
#endif
