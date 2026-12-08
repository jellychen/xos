/**
 * @file d3d-layered-renderer.h
 * @brief Submits alpha-aware Skia frames to the Windows compositor.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_WINDOWS_D3D_LAYERED_RENDERER_H
#define NXR_UI_PLATFORM_BACKEND_WINDOWS_D3D_LAYERED_RENDERER_H

#if defined(NXR_UI_WINDOWS_D3D)
#include "../../window-metrics.h"

#include "include/core/SkRefCnt.h"

#include <windows.h>
#include <memory>

class SkSurface;

namespace XOS::UI::Detail {

/**
 * @brief Owns the D3D12 context and composition swap chain of a transparent HWND.
 */
class D3dLayeredRenderer final {
public:

    /**
     * @brief Create the compositor target before the host becomes visible.
     * @param window HWND with the no-redirection extended style.
     */
    explicit D3dLayeredRenderer(HWND window);

    /**
     * @brief Release native frame buffers before the parent HWND is destroyed.
     */
    ~D3dLayeredRenderer();

    /**
     * @brief Verify hardware initialization and subsequent device health.
     * @return True while this renderer can submit GPU work.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Wrap the current premultiplied swap-chain buffer for direct Skia drawing.
     * @param metrics Drawable dimensions in physical pixels.
     * @return Frame surface, or null on a native error.
     */
    [[nodiscard]] sk_sp<SkSurface> Acquire(const WindowMetrics& metrics);

    /**
     * @brief Submit Skia work and present its texture on the same GPU queue.
     * @param surface Current frame obtained from Acquire.
     * @return True when DXGI accepted the frame.
     */
    bool Present(SkSurface& surface);

    /**
     * @brief Release the current frame, retiring skipped work after a geometry change.
     */
    void Finish() noexcept;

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
