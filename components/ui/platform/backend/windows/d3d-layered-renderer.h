/**
 * @file d3d-layered-renderer.h
 * @brief Submits alpha-aware Skia frames to the Windows compositor.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_WINDOWS_D3D_LAYERED_RENDERER_H
#define NXR_UI_PLATFORM_BACKEND_WINDOWS_D3D_LAYERED_RENDERER_H

#if defined(NXR_UI_WINDOWS_D3D)
#include "win32-gpu-renderer.h"

#include "include/core/SkRefCnt.h"

#include <windows.h>
#include <memory>

class SkSurface;

namespace XOS::UI::Detail {

/**
 * @brief Owns the D3D12 context and composition swap chain for a Win32 HWND.
 */
class D3dLayeredRenderer final : public Win32GpuRenderer {
public:

    /**
     * @brief Create the compositor target before the host becomes visible.
     * @param window HWND with an available lower compositor target.
     */
    explicit D3dLayeredRenderer(HWND window);

    /**
     * @brief Release native frame buffers before the parent HWND is destroyed.
     */
    ~D3dLayeredRenderer() override;

    /**
     * @brief Verify hardware initialization and subsequent device health.
     * @return True while this renderer can submit GPU work.
     */
    [[nodiscard]] bool IsValid() const noexcept override;

    /**
     * @brief Wrap the current premultiplied swap-chain buffer for direct Skia drawing.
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
