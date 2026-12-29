/**
 * @file egl-renderer.h
 * @brief Provides native EGL GPU rasterization for Linux desktop windows.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_EGL_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_EGL_RENDERER_H

#include "../../../renderer/nerion-host.h"

#include "../../window-metrics.h"

#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#include "egl-driver.h"

#include <optional>

namespace XOS::UI::Detail {

class DmaBufImporter;

/**
 * @brief Binds a private GLES context for the duration of one window frame.
 */
class EglRenderer final {
public:

    /**
     * @brief Bind a native window whose color layout matches an EGL configuration.
     * @param display Initialized EGL platform display borrowed for the renderer lifetime.
     * @param nativeWindow Platform window handle passed to EGL during creation.
     * @param visual Required native visual, or empty for Wayland.
     * @param requireAlpha True to require an eight-bit destination alpha channel.
     * @param allowPacedSwap True when the platform can use a one-tick EGL swap interval.
     */
    EglRenderer(
        EglDisplay            display,
        void*                 nativeWindow,
        std::optional<EGLint> visual,
        bool                  requireAlpha,
        bool                  allowPacedSwap);

    /**
     * @brief Release Skia resources before retiring EGL objects.
     */
    ~EglRenderer();

    /**
     * @brief Check whether EGL and Ganesh initialized successfully.
     * @return True for a usable graphics device.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Identify this window's EGL display while its context is bound on the UI thread.
     * @return Borrowed EGL display, or EGL_NO_DISPLAY when drawing with another renderer.
     */
    [[nodiscard]] EGLDisplay GetActiveDisplay() const noexcept;

    /**
     * @brief Acquire the GPU surface sized for the native window.
     * @param metrics Physical drawable size.
     * @param allowPacedSwap True if the current frame can use the driver's one-tick swap interval.
     * @return Reusable GPU surface, or empty when unavailable.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics, bool allowPacedSwap = true);

    /**
     * @brief Submit the current Skia frame and swap the native window buffers.
     * @param surface Frame returned by Acquire.
     * @return True when EGL accepted the swap.
     */
    [[nodiscard]] bool Swap(SkSurface& surface);

    /**
     * @brief Restore the EGL context that was current before this window painted.
     */
    void Finish() noexcept;

private:

    /**
     * @brief Check whether the current surface matches the requested frame size.
     * @param width Horizontal extent in the target coordinate space.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool MatchesDrawable(int width, int height) noexcept;

    /**
     * @brief Initialize a private GLES device for the chosen EGL surface.
     * @param config Configuration matching the attached surface.
     */
    void Initialize(EGLConfig config);

    /**
     * @brief Remember the current native binding and activate this renderer.
     * @return True when the renderer is current on this thread.
     */
    [[nodiscard]] bool Bind() noexcept;

    /**
     * @brief Borrowed platform EGL display.
     */
    const EglDriver& driver_;

    /**
     * @brief Initialized EGL display owned by the desktop connection.
     */
    EGLDisplay display_ = EGL_NO_DISPLAY;

    /**
     * @brief Owned GLES context used by this window's Ganesh device.
     */
    EGLContext egl_context_ = EGL_NO_CONTEXT;

    /**
     * @brief Native window surface used to bind the context.
     */
    EGLSurface drawable_ = EGL_NO_SURFACE;

    /**
     * @brief Default framebuffer format for the selected window configuration.
     */
    GrGLenum window_format_ = 0;

    /**
     * @brief Stencil bits supplied by the native configuration.
     */
    EGLint window_stencil_bits_ = 0;

    /**
     * @brief Lowest swap interval supported by the selected window configuration.
     */
    EGLint window_swap_interval_ = 0;

    /**
     * @brief True after EGL or Ganesh fails and the window must replace this renderer.
     */
    bool failed_ = false;

    /**
     * @brief Ganesh device that owns the frame and tile GPU resources.
     */
    sk_sp<GrDirectContext> context_;
#if defined(XOS_UI_VIDEO_EGL)
    /**
     * @brief Video resources tied to this GL context.
     */
    std::unique_ptr<DmaBufImporter> video_;
#endif

#if defined(XOS_UI_HAS_NERION)
    /**
     * @brief Embedded scene producer, retired before the native device and its window.
     */
    std::unique_ptr<NerionHost> nerion_;
#endif

    /**
     * @brief Retained render target at the current window size.
     */
    sk_sp<SkSurface> surface_;

    /**
     * @brief Previous display binding restored when a paint scope exits.
     */
    EGLDisplay previous_display_ = EGL_NO_DISPLAY;

    /**
     * @brief Previous drawing surface, if any.
     */
    EGLSurface previous_draw_ = EGL_NO_SURFACE;

    /**
     * @brief Previous read surface, if any.
     */
    EGLSurface previous_read_ = EGL_NO_SURFACE;

    /**
     * @brief Previous graphics context, if any.
     */
    EGLContext previous_context_ = EGL_NO_CONTEXT;

    /**
     * @brief True while the renderer owns the current thread binding.
     */
    bool bound_ = false;
};

}

#endif
