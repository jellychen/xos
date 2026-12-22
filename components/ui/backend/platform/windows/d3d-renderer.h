/**
 * @file d3d-renderer.h
 * @brief Presents Skia frames through a Win32 or DirectComposition D3D12 swap chain.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_D3D_RENDERER_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_D3D_RENDERER_H

#if defined(NXR_UI_WINDOWS_D3D)
#include <windows.h>

#include "win32-gpu-renderer.h"

#include "include/core/SkRefCnt.h"

#include <memory>

class SkSurface;

namespace XOS::UI::Detail {

/**
 * @brief Owns the D3D12 context and native swap chain for a Win32 UI window.
 */
class D3dRenderer final : public Win32GpuRenderer {
public:

    /**
     * @brief Prepare the native presentation transport before the host becomes visible.
     * @param window Host HWND receiving Win32 messages and native controls.
     * @param layered True when the window requires premultiplied alpha.
     */
    D3dRenderer(HWND window, bool layered);

    /**
     * @brief Release native frame buffers before the parent HWND is destroyed.
     */
    ~D3dRenderer() override;

    /**
     * @brief Verify hardware initialization and subsequent device health.
     * @return True while this renderer can submit GPU work.
     */
    [[nodiscard]] bool IsValid() const noexcept override;

    /**
     * @brief Inspect resize composition state on the UI thread.
     * @return True until the outgoing visual is detached.
     */
    [[nodiscard]] bool HasResizeBacking() const noexcept override;

    /**
     * @brief Inspect presentation storage on the window thread.
     * @return True when the renderer owns releasable swap-chain buffers.
     */
    [[nodiscard]] bool HasPresentationBuffers() const noexcept override;

    /**
     * @brief Detach presentation textures while keeping the D3D device and context alive.
     */
    void ReleaseMinimizedBuffers() noexcept override;

    /**
     * @brief Query local GPU memory for this process on the active adapter.
     * @return DXGI usage in bytes, or no value when unavailable.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetLocalVideoMemoryBytes() const noexcept override;

    /**
     * @brief Detach the previous swap chain after the last resize settles.
     */
    void OnResizeTimer() noexcept override;

    /**
     * @brief Wrap the current swap-chain buffer for direct Skia drawing.
     * @param metrics Drawable dimensions in physical pixels.
     * @return Frame surface, or null on a native error.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics) override;

    /**
     * @brief Finish drawing an unattached replacement before the HWND expands.
     * @param surface Complete client image borrowed from this renderer.
     */
    void PrepareResize(SkSurface& surface) noexcept override;

    /**
     * @brief Submit Skia work and present its texture on the same GPU queue.
     * @param surface Current frame obtained from Acquire.
     * @return True when DXGI accepted the frame.
     */
    bool Present(SkSurface& surface) override;

    /**
     * @brief Release the current frame, retiring skipped work after a geometry change.
     */
    void Finish() noexcept override;

private:

    /**
     * @brief Windows and Skia resource implementation private to the backend.
     */
    struct State;

    /**
     * @brief GPU state retained until all frame submissions have been retired.
     */
    std::unique_ptr<State> state_;
};

}
#endif

#endif
