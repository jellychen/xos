/**
 * @file win32-gpu-renderer.h
 * @brief Defines the direct GPU presentation contract for Win32 windows.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_GPU_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_GPU_RENDERER_H

#include "backend/window-metrics.h"
#include "backend/win32-gpu-backend.h"

#include "include/core/SkSurface.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <optional>

namespace XOS::UI::Detail {

/**
 * @brief Notify the host of a drawable exposure using the child HWND in WPARAM.
 */
inline constexpr UINT kWin32GpuDrawableExposed = WM_APP + 0x4f;

/**
 * @brief Host-local timer reserved for retiring a temporary resize visual.
 */
inline constexpr UINT_PTR kResizeBackingTimer = 0x584f5352;

/**
 * @brief Host-local timer for dropping presentation buffers after a sustained minimize.
 */
inline constexpr UINT_PTR kMinimizedBufferTimer = 0x584f534d;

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
     * @brief Inspect resize composition state on the UI thread.
     * @return True until the outgoing visual is detached.
     */
    [[nodiscard]] virtual bool HasResizeBacking() const noexcept {
        return false;
    }

    /**
     * @brief Inspect presentation storage on the window thread.
     * @return True when the renderer owns releasable swap-chain buffers.
     */
    [[nodiscard]] virtual bool HasPresentationBuffers() const noexcept {
        return false;
    }

    /**
     * @brief Release idle swap-chain buffers outside a paint on a minimized host.
     */
    virtual void ReleaseMinimizedBuffers() noexcept {
    }

    /**
     * @brief Query local GPU memory for this process on the active adapter.
     * @return DXGI usage in bytes, or no value when unavailable.
     */
    [[nodiscard]] virtual std::optional<std::uint64_t> GetLocalVideoMemoryBytes() const noexcept {
        return std::nullopt;
    }

    /**
     * @brief Drop obsolete compositor content when a resize ends without another paint.
     */
    virtual void OnResizeTimer() noexcept {
    }

    /**
     * @brief Bind or acquire a frame with the current client size.
     * @param metrics Physical size and scale of the client.
     * @return GPU surface borrowed until the paint finishes, or empty if unavailable.
     */
    [[nodiscard]] virtual sk_sp<SkSurface> Acquire(WindowMetrics metrics) = 0;

    /**
     * @brief Finish pending GPU work on a detached resize target if supported.
     * @param surface Borrowed surface that will receive no more drawing.
     */
    virtual void PrepareResize(SkSurface& surface) noexcept {
        static_cast<void>(surface);
    }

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
 * @param allowFallback Whether to try other hardware APIs on failure.
 * @return Owned direct renderer, or empty when all candidates failed.
 */
[[nodiscard]] std::unique_ptr<Win32GpuRenderer>
CreateWin32GpuRenderer(HWND window, bool layered, Win32GpuBackend& next, bool allowFallback = true);

}

#endif
