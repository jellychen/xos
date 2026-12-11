/**
 * @file platform.cc
 * @brief Selects available native presentation adapters and constructs CPU canvases.
 */

#include "platform.h"
#include "../core/failure.h"

#if defined(XOS_PICASSO_HAS_APPKIT)
#include "macos/appkit-window-surface.h"
#endif
#if defined(XOS_PICASSO_HAS_UIKIT)
#include "ios/uikit-window-surface.h"
#endif
#if defined(XOS_PICASSO_HAS_WIN32)
#include "windows/win32-window-surface.h"
#endif
#if defined(XOS_PICASSO_HAS_X11)
#include "linux/x11-window-surface.h"
#endif
#if defined(XOS_PICASSO_HAS_WAYLAND)
#include "linux/wayland-window-surface.h"
#endif
#if defined(XOS_PICASSO_HAS_ANDROID_WINDOW)
#include "android/android-window-surface.h"
#endif
#if defined(XOS_PICASSO_HAS_HARMONY_WINDOW)
#include "harmony/harmony-window-surface.h"
#endif

#include <stdexcept>

namespace XOS::Picasso {

namespace {

/**
 * @brief Resolves the backend indicated by a generic native handle.
 * @param window Host descriptor using a specific protocol or automatic selection.
 * @return Selected protocol if inferable.
 */
WindowSystem ResolveSystem(const NativeWindow& window) noexcept {
    if (window.system_ != WindowSystem::AUTOMATIC) {
        return window.system_;
    }
#if defined(XOS_PICASSO_HAS_APPKIT)
    return WindowSystem::APPKIT;
#elif defined(XOS_PICASSO_HAS_UIKIT)
    return WindowSystem::UIKIT;
#elif defined(XOS_PICASSO_HAS_WIN32)
    return WindowSystem::WIN32;
#elif defined(XOS_PICASSO_HAS_ANDROID_WINDOW)
    return WindowSystem::ANDROID;
#elif defined(XOS_PICASSO_HAS_HARMONY_WINDOW)
    return WindowSystem::HARMONY;
#else
    if (window.id_ != 0) {
        return WindowSystem::X11;
    }
    return WindowSystem::WAYLAND;
#endif
}

}

/**
 * @brief Creates a canvas over an existing image.
 * @param image Stable destination raster.
 * @return Borrowing canvas.
 */
Canvas Platform::CreateCanvas(Image& image) noexcept {
    return Canvas(image);
}

/**
 * @brief Creates a canvas that writes straight into native pixels.
 * @param width Device-pixel width.
 * @param height Device-pixel height.
 * @param pixels Caller-owned packed native raster.
 * @return Canvas wrapping supplied pixels.
 */
Canvas Platform::CreateCanvas(int width, int height, std::span<std::uint32_t> pixels) {
    return Canvas::ForMemory(width, height, pixels);
}

/**
 * @brief Creates a backed canvas for an external pixel layout.
 * @param buffer Borrowed presentation buffer.
 * @return Canvas exporting to that buffer.
 */
Canvas Platform::CreateCanvas(PixelBuffer buffer) {
    return Canvas::ForMemory(buffer);
}

/**
 * @brief Reuses a host presentation adapter.
 * @param surface Borrowed surface.
 * @return Canvas that submits frames through the adapter.
 */
Canvas Platform::CreateCanvas(WindowSurface& surface) {
    return Canvas::ForWindow(surface);
}

/**
 * @brief Wraps an embedded or operating-system framebuffer and its submission routine.
 * @param buffer Caller-owned output storage.
 * @param submit Optional synchronous presentation routine.
 * @param context Opaque caller context.
 * @return Canvas owning its presentation adapter.
 */
Canvas
Platform::CreateCanvas(PixelBuffer buffer, FramebufferSurface::Submit submit, void* context) {
    return Canvas::ForWindow(std::make_unique<FramebufferSurface>(buffer, submit, context));
}

/**
 * @brief Creates a canvas suited to the native window descriptor.
 * @param window Host-provided handles and geometry.
 * @return Canvas owning the requested presentation adapter.
 */
Canvas Platform::CreateCanvas(const NativeWindow& window) {
    switch (ResolveSystem(window)) {
#if defined(XOS_PICASSO_HAS_APPKIT)
    case WindowSystem::APPKIT:
        return Canvas::ForWindow(std::make_unique<AppKitWindowSurface>(window.surface_));
#endif
#if defined(XOS_PICASSO_HAS_UIKIT)
    case WindowSystem::UIKIT:
        return Canvas::ForWindow(std::make_unique<UIKitWindowSurface>(window.surface_));
#endif
#if defined(XOS_PICASSO_HAS_WIN32)
    case WindowSystem::WIN32:
        return Canvas::ForWindow(std::make_unique<Win32WindowSurface>(window.surface_));
#endif
#if defined(XOS_PICASSO_HAS_X11)
    case WindowSystem::X11:
        return Canvas::ForWindow(std::make_unique<X11WindowSurface>(window.display_, window.id_));
#endif
#if defined(XOS_PICASSO_HAS_WAYLAND)
    case WindowSystem::WAYLAND:
        return Canvas::ForWindow(std::make_unique<WaylandWindowSurface>(
            window.display_, window.surface_, window.width_, window.height_, window.scale_));
#endif
#if defined(XOS_PICASSO_HAS_ANDROID_WINDOW)
    case WindowSystem::ANDROID:
        return Canvas::ForWindow(std::make_unique<AndroidWindowSurface>(window.surface_));
#endif
#if defined(XOS_PICASSO_HAS_HARMONY_WINDOW)
    case WindowSystem::HARMONY:
        return Canvas::ForWindow(
            std::make_unique<HarmonyWindowSurface>(window.surface_, window.width_, window.height_));
#endif
    default:
        Detail::Fail<std::invalid_argument>(
            "Picasso native window backend is not enabled on this target");
    }
}

}
