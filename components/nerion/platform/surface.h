/**
 * @file surface.h
 * @brief Type of host object held by the surface adapter.
 */

#ifndef NXR_PLATFORM_SURFACE_H
#define NXR_PLATFORM_SURFACE_H

#include <memory>

namespace XOS::Nerion {

/**
 * @brief Type of host object held by the surface adapter.
 */
enum class SurfaceKind {
    /**
     * @brief CAMetalLayer on macOS, iOS, tvOS or visionOS.
     */
    APPLE_LAYER,

    /**
     * @brief HWND on Windows.
     */
    WIN32_WINDOW,

    /**
     * @brief ANativeWindow on Android.
     */
    ANDROID_WINDOW,

    /**
     * @brief Linux X11 Display and Window.
     */
    X11_WINDOW,

    /**
     * @brief Linux Wayland display and wl_surface.
     */
    WAYLAND_SURFACE,

    /**
     * @brief CAEAGLLayer for native iOS OpenGL ES presentation.
     */
    APPLE_EAGL_LAYER
};

/**
 * @brief Native presentation object supplied by the application, with optional retained ownership.
 */
class Surface final {
public:

    /**
     * @brief Borrow a native handle. Keep it alive until DetachSurface() or renderer destruction.
     * @param kind Native type carried by handle.
     * @param handle Host-owned native object.
     * @return Surface with host-managed lifetime.
     */
    [[nodiscard]] static Surface Borrow(SurfaceKind kind, void* handle);

    /**
     * @brief Keep the host-provided ownership token alive while this surface is attached.
     * @param kind Native type carried by handle.
     * @param handle Native pointer with a retention token and deleter.
     * @return Surface retaining that ownership token.
     */
    [[nodiscard]] static Surface Retain(SurfaceKind kind, std::shared_ptr<void> handle);

    /**
     * @brief Borrow a Win32 HWND for the lifetime of an exclusive window attachment.
     * @param window Handle owned by the application until detach or renderer destruction.
     * @return Surface ready for ANGLE or Vulkan presentation.
     */
    [[nodiscard]] static Surface BorrowWin32(void* window) {
        return Borrow(SurfaceKind::WIN32_WINDOW, window);
    }

    /**
     * @brief Borrow an X11 window for native Vulkan presentation.
     * @param display Connected Xlib Display pointer.
     * @param window Window XID on that display.
     * @return Surface whose display and window must outlive attachment.
     */
    [[nodiscard]] static Surface BorrowX11(void* display, unsigned long window, unsigned long visual = 0);

    /**
     * @brief Borrow a Wayland surface for native Vulkan presentation.
     * @param display Connected wl_display pointer.
     * @param surface Configured wl_surface owned by the application's window.
     * @return Surface whose display and window must outlive attachment.
     */
    [[nodiscard]] static Surface BorrowWayland(void* display, void* surface);

    /**
     * @brief Identify how the receiving backend should interpret nativeHandle().
     */
    [[nodiscard]] SurfaceKind Kind() const noexcept {
        return kind_;
    }

    /**
     * @brief Borrow the original platform pointer or handle.
     */
    [[nodiscard]] void* NativeHandle() const noexcept {
        return handle_;
    }

    /**
     * @brief Borrow the display connection for a Linux window.
     * @return Xlib or Wayland display, or null for native single-handle windows.
     */
    [[nodiscard]] void* NativeDisplay() const noexcept {
        return display_;
    }

    /**
     * @brief Return the numeric X11 window identifier.
     * @return Window XID, or zero for other native surface types.
     */
    [[nodiscard]] unsigned long X11Window() const noexcept {
        return x11_window_;
    }

    /**
     * @brief Get the visual used when choosing the native X11 window's EGLConfig.
     * @return X11 visual ID or zero when unconstrained.
     */
    [[nodiscard]] unsigned long X11Visual() const noexcept { return x11_visual_; }

    /**
     * @brief Require the desktop compositor to preserve the renderer's premultiplied alpha.
     */
    [[nodiscard]] Surface WithCompositorAlpha() const {
        auto copy = *this;
        copy.compositor_alpha_ = true;
        return copy;
    }

    /**
     * @brief Whether presenting this surface as opaque would violate the host contract.
     */
    [[nodiscard]] bool RequiresCompositorAlpha() const noexcept { return compositor_alpha_; }

private:

    /**
     * @brief Construct a surface after the factory has validated the handle.
     */
    Surface(SurfaceKind kind, void* handle, std::shared_ptr<void> owner) noexcept;

    /**
     * @brief Runtime native type tag.
     */
    SurfaceKind kind_;

    /**
     * @brief Per-pixel alpha required by transparent desktop windows.
     */
    bool compositor_alpha_{};

    /**
     * @brief Opaque handle consumed by the platform graphics adapter.
     */
    void* handle_;

    /**
     * @brief Optional lifetime token supplied by the host.
     */
    std::shared_ptr<void> owner_;

    /**
     * @brief Borrowed display for Linux presentation.
     */
    void* display_{};

    /**
     * @brief Numeric X11 window handle when kind_ is X11_WINDOW.
     */
    unsigned long x11_window_{};

    /**
     * @brief Optional X11 visual required by EGL window creation.
     */
    unsigned long x11_visual_{};
};

}  // namespace XOS::Nerion
#endif
