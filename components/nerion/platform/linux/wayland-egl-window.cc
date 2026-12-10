/**
 * @file wayland-egl-window.cc
 * @brief Opens the system Wayland EGL transport only for a native Wayland drawable.
 */

#include "wayland-egl-window.h"

#include <dlfcn.h>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve the small stable wl_egl_window ABI without linking it into other backends.
 * @param surface Native wl_surface retained by the window shell.
 * @throws std::runtime_error If the native library or window is unavailable.
 */
WaylandEglWindow::WaylandEglWindow(void* surface) {
    library_ = dlopen("libwayland-egl.so.1", RTLD_NOW | RTLD_LOCAL);
    if (library_) {
        using Create      = void* (*)(void*, int, int);
        const auto create = reinterpret_cast<Create>(dlsym(library_, "wl_egl_window_create"));
        destroy_ = reinterpret_cast<decltype(destroy_)>(dlsym(library_, "wl_egl_window_destroy"));
        resize_  = reinterpret_cast<decltype(resize_)>(dlsym(library_, "wl_egl_window_resize"));
        if (create && destroy_ && resize_) {
            window_ = create(surface, 1, 1);
        }
        if (window_) {
            return;
        }
        dlclose(library_);
    }
    throw std::runtime_error("Could not create the native Wayland EGL window");
}

/**
 * @brief Release the EGL transport after its presentation surface was detached.
 */
WaylandEglWindow::~WaylandEglWindow() {
    destroy_(window_);
    dlclose(library_);
}

/**
 * @brief Resize only for drawable extents accepted by Wayland.
 * @param size Physical buffer dimensions.
 */
void WaylandEglWindow::Resize(PixelSize size) const noexcept {
    if (size.width_ > 0 && size.height_ > 0) {
        resize_(window_, size.width_, size.height_, 0, 0);
    }
}

}
