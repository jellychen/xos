/**
 * @file surface.cc
 * @brief Wraps borrowed or retained native presentation handles.
 */

#include "surface.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Store the validated native pointer and optional retention token.
 * @param kind Kind of resource or operation selected by the caller.
 * @param handle Backend or scene handle for the selected resource.
 * @param owner Owner keeping the borrowed native surface alive.
 */
Surface::Surface(SurfaceKind kind, void* handle, std::shared_ptr<void> owner) noexcept
    : kind_(kind), handle_(handle), owner_(std::move(owner)) {
}

/**
 * @brief Validate and wrap a handle whose lifetime remains with the host.
 * @param kind Kind of resource or operation selected by the caller.
 * @param handle Backend or scene handle for the selected resource.
 * @return Surface configuration returned by the operation.
 */
Surface Surface::Borrow(SurfaceKind kind, void* handle) {
    if (kind == SurfaceKind::X11_WINDOW || kind == SurfaceKind::WAYLAND_SURFACE) {
        throw std::invalid_argument("Use BorrowX11 or BorrowWayland with the native display");
    }
    if (!handle) {
        throw std::invalid_argument("A surface requires a native handle");
    }
    return Surface{kind, handle, {}};
}

/**
 * @brief Capture the raw pointer before transferring the shared ownership token.
 * @param kind Kind of resource or operation selected by the caller.
 * @param handle Backend or scene handle for the selected resource.
 * @return Surface configuration returned by the operation.
 */
Surface Surface::Retain(SurfaceKind kind, std::shared_ptr<void> handle) {
    /*
     * Share the validation used by borrowed handles before transferring the ownership token.
     */
    auto surface   = Borrow(kind, handle.get());
    surface.owner_ = std::move(handle);
    return surface;
}

/**
 * @brief Pair a borrowed X11 Display and Window for native Vulkan presentation.
 * @param display Connected Xlib display.
 * @param window Window identifier allocated by the host.
 * @return Borrowed Linux window.
 */
Surface Surface::BorrowX11(void* display, unsigned long window, unsigned long visual) {
    /*
     * WSI needs both native handles to identify a desktop window.
     */
    if (!display || !window) {
        throw std::invalid_argument("An X11 surface requires a display and a window");
    }
    Surface result{SurfaceKind::X11_WINDOW, nullptr, {}};
    result.display_    = display;
    result.x11_window_ = window;
    result.x11_visual_ = visual;
    return result;
}

/**
 * @brief Pair a borrowed wl_display and wl_surface for native Vulkan presentation.
 * @param display Connected Wayland display.
 * @param surface Configured Wayland surface.
 * @return Borrowed Linux window.
 */
Surface Surface::BorrowWayland(void* display, void* surface) {
    /*
     * A Wayland surface is only valid on the connection that created it.
     */
    if (!display || !surface) {
        throw std::invalid_argument("A Wayland surface requires a display and a surface");
    }
    Surface result{SurfaceKind::WAYLAND_SURFACE, surface, {}};
    result.display_ = display;
    return result;
}

}  // namespace XOS::Nerion
