/**
 * @file surface-kind.h
 * @brief Identifies a window ABI without including native graphics headers.
 */

#ifndef NXR_RENDER_PLATFORM_SURFACE_KIND_H
#define NXR_RENDER_PLATFORM_SURFACE_KIND_H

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
     * @brief Desktop X11 Display and Window.
     */
    X11_WINDOW,

    /**
     * @brief Desktop Wayland display and wl_surface.
     */
    WAYLAND_SURFACE,

    /**
     * @brief CAEAGLLayer for native iOS OpenGL ES presentation.
     */
    APPLE_EAGL_LAYER,

    /**
     * @brief OHNativeWindow supplied by a HarmonyOS or OpenHarmony application.
     */
    OHOS_WINDOW,
};

}  // namespace XOS::Nerion
#endif
