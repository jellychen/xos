/**
 * @file d3d-renderer.h
 * @brief Presents Skia frames through a Win32 or DirectComposition D3D12 swap chain.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_WINDOWS_D3D_RENDERER_H
#define NXR_UI_PLATFORM_BACKEND_WINDOWS_D3D_RENDERER_H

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
     * @brief Identify the child whose exposures can trigger another UI paint.
     * @return Borrowed HWND for opaque windows, or null for host-window composition.
     */
    [[nodiscard]] HWND GetNativeDrawable() const noexcept override;

    /**
     * @brief Wrap the current swap-chain buffer for direct Skia drawing.
     * @param metrics Drawable dimensions in physical pixels.
     * @return Frame surface, or null on a native error.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(WindowMetrics metrics) override;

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
