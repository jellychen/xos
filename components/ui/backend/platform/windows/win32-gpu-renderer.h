/**
 * @file win32-gpu-renderer.h
 * @brief Defines the direct GPU presentation contract for Win32 windows.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_GPU_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_GPU_RENDERER_H

#include "backend/window-metrics.h"

#include "include/core/SkSurface.h"

#include <windows.h>

#include <memory>

namespace XOS::UI::Detail {

/**
 * @brief Notify the host of a drawable exposure using the child HWND in WPARAM.
 */
inline constexpr UINT kWin32GpuDrawableExposed = WM_APP + 0x4f;

/**
 * @brief Hardware candidates in the order used for each Win32 window.
 */
enum class Win32GpuBackend {
    ANGLE_VULKAN,
    ANGLE_D3D,
    VULKAN,
    D3D,
    END
};

/**
 * @brief Renders Skia into a native GPU drawable without staging through CPU pixels.
 */
class Win32GpuRenderer {
public:

    /**
     * @brief Release the renderer and its native drawable.
     */
    virtual ~Win32GpuRenderer() = default;

    /**
     * @brief Check whether the renderer can still produce frames.
     * @return False after a permanent initialization, device or transport failure.
     */
    [[nodiscard]] virtual bool IsValid() const noexcept = 0;

    /**
     * @brief Get the child window that owns the native swap chain, when present.
     * @return Borrowed HWND for the lifetime of the renderer, or null for host composition.
     */
    [[nodiscard]] virtual HWND GetNativeDrawable() const noexcept {
        return nullptr;
    }

    /**
     * @brief Bind or acquire a frame with the current client size.
     * @param metrics Physical size and scale of the client.
     * @return GPU surface borrowed until the paint finishes, or empty if unavailable.
     */
    [[nodiscard]] virtual sk_sp<SkSurface> Acquire(WindowMetrics metrics) = 0;

    /**
     * @brief Submit the native buffer to the compositor or window system.
     * @param surface Surface returned by Acquire for this paint.
     * @return True after the native API accepts the buffer.
     */
    [[nodiscard]] virtual bool Present(SkSurface& surface) = 0;

    /**
     * @brief Release frame resources and restore any previous graphics binding.
     */
    virtual void Finish() noexcept = 0;
};

/**
 * @brief Create a child drawable isolated from the host's GDI fallback and input handling.
 * @param parent Host window retaining the platform event handlers.
 * @param composited True when the child uses an alpha-preserving compositor surface.
 * @return Owned HWND or null on creation failure.
 */
[[nodiscard]] HWND CreateGpuDrawable(HWND parent, bool composited);

/**
 * @brief Size and show a GPU child below native controls in the host.
 * @param drawable Child drawable to resize.
 * @param metrics Current physical client size.
 * @return True if the drawable has the requested extent.
 */
[[nodiscard]] bool SizeGpuDrawable(HWND drawable, WindowMetrics metrics);

/**
 * @brief Try the next available hardware backend and advance the fallback cursor.
 * @param window Borrowed live Win32 host.
 * @param layered Whether the drawable must preserve per-pixel alpha.
 * @param next Next candidate to try, advanced past any attempted candidates.
 * @return Owned direct renderer, or empty when all candidates failed.
 */
[[nodiscard]] std::unique_ptr<Win32GpuRenderer>
CreateWin32GpuRenderer(HWND window, bool layered, Win32GpuBackend& next);

}

#endif
