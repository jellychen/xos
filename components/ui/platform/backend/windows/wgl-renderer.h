/**
 * @file wgl-renderer.h
 * @brief Provides a native OpenGL drawing context for the Windows UI backend.
 */

#ifndef NXR_UI_PLATFORM_WINDOWS_WGL_RENDERER_H
#define NXR_UI_PLATFORM_WINDOWS_WGL_RENDERER_H

#include "../../window-metrics.h"

#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#include <windows.h>

namespace XOS::UI::Detail {

/**
 * @brief Owns a child drawable and its native back buffer for a non-layered Win32 window.
 */
class WglRenderer final {
public:

    /**
     * @brief Initialize Ganesh on a hardware-accelerated WGL pixel format.
     * @param parent Borrowed non-layered host window. The host keeps its GDI pixel format.
     */
    explicit WglRenderer(HWND parent);

    /**
     * @brief Release Ganesh before destroying the native GL device.
     */
    ~WglRenderer();

    /**
     * @brief Check whether hardware rendering was configured.
     * @return True for an initialized device.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Bind the GPU and prepare the current window-sized frame.
     * @param metrics Physical drawable dimensions.
     * @return Ganesh surface, or empty when unavailable.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics);

    /**
     * @brief Submit the native window back buffer.
     * @param surface Current Ganesh surface wrapping the back buffer.
     * @return True when Windows accepted the swap.
     */
    [[nodiscard]] bool Swap(SkSurface& surface);

    /**
     * @brief Restore the thread's previous WGL binding after painting.
     */
    void Finish() noexcept;

private:

    /**
     * @brief Bind the renderer and remember the calling thread's previous context.
     * @return True if the renderer is current.
     */
    [[nodiscard]] bool Bind() noexcept;

    /**
     * @brief Owned child window whose pixel format belongs exclusively to WGL.
     */
    HWND drawable_ = nullptr;

    /**
     * @brief Borrowed device context of the native drawable, returned with ReleaseDC.
     */
    HDC device_ = nullptr;

    /**
     * @brief Owned hardware GL context.
     */
    HGLRC wgl_context_ = nullptr;

    /**
     * @brief Ganesh device shared by the frame and its cached tiles.
     */
    sk_sp<GrDirectContext> context_;

    /**
     * @brief GPU backing retained until the window size changes.
     */
    sk_sp<SkSurface> surface_;

    /**
     * @brief Device of the previous WGL context, if any.
     */
    HDC previous_device_ = nullptr;

    /**
     * @brief Graphics context current before the frame, if any.
     */
    HGLRC previous_context_ = nullptr;

    /**
     * @brief True while the renderer has a scoped native binding.
     */
    bool bound_ = false;

    /**
     * @brief True when the native window can no longer accept a GPU swap.
     */
    bool swap_failed_ = false;

    /**
     * @brief Whether the selected default framebuffer has an 8-bit alpha channel.
     */
    bool has_alpha_ = false;

    /**
     * @brief Stencil bits supplied by the native pixel format.
     */
    int stencil_bits_ = 0;
};

}

#endif
