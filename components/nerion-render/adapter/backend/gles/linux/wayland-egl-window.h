/**
 * @file wayland-egl-window.h
 * @brief Adapts a compositor surface to EGL without a Wayland dependency in headless clients.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_LINUX_WAYLAND_EGL_WINDOW_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_LINUX_WAYLAND_EGL_WINDOW_H

#include "../../../../core/pixel-size.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Owns the Wayland EGL wrapper through destruction of its corresponding EGLSurface.
 */
class WaylandEglWindow final {
public:

    /**
     * @brief Load the system Wayland EGL transport and wrap the borrowed surface.
     * @param surface Configured native wl_surface.
     * @throws std::runtime_error When the transport or window cannot be created.
     */
    explicit WaylandEglWindow(void* surface);

    /**
     * @brief Release the wrapper before unloading its library.
     */
    ~WaylandEglWindow();
    WaylandEglWindow(const WaylandEglWindow&)            = delete;
    WaylandEglWindow& operator=(const WaylandEglWindow&) = delete;

    /**
     * @brief Borrow the ABI handle passed to EGL.
     * @return Live wl_egl_window.
     */
    [[nodiscard]] void* Handle() const noexcept {
        return window_;
    }

    /**
     * @brief Notify the window system of a new framebuffer extent.
     * @param size Physical buffer dimensions. Empty extents pause presentation.
     */
    void Resize(PixelSize size) const noexcept;

private:

    /**
     * @brief Runtime pinned for the wrapper lifetime.
     */
    void* library_{};

    /**
     * @brief Owned wl_egl_window, distinct from the borrowed wl_surface.
     */
    void* window_{};

    /**
     * @brief Runtime destruction entry point.
     */
    void (*destroy_)(void*){};

    /**
     * @brief Runtime resize entry point with zero origin offsets.
     */
    void (*resize_)(void*, int, int, int, int){};
};
}

#endif
