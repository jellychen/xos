/**
 * @file win32-composition.h
 * @brief Shares one DirectComposition visual tree per browser host window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_COMPOSITION_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_COMPOSITION_H

#if defined(NXR_UI_WEBVIEW2)
#include <windows.h>
#include <dcomp.h>
#include <wrl/client.h>
#include <d3d11.h>

class SkImage;

namespace XOS::UI::Detail {

/**
 * @brief Owns the topmost visual tree shared by layered WebViews in one HWND.
 */
class Win32Composition final {
public:

    /**
     * @brief Attach the browser visual tree to a live window.
     * @param window Same-process HWND valid through native browser teardown.
     * @return True when the device can commit its root visual.
     */
    [[nodiscard]] bool Start(HWND window);
    void ClipFrame(int width, int height, float radius) noexcept;

    /**
     * @brief Create a viewport visual and its whole-document opacity effect.
     * @param visual Owned result slot for the viewport.
     * @param opacity Owned result slot for its effect group.
     * @return True when the visual is attached to the window's tree.
     */
    [[nodiscard]] bool Append(
        Microsoft::WRL::ComPtr<IDCompositionVisual>&      viewport,
        Microsoft::WRL::ComPtr<IDCompositionVisual>&      visual,
        Microsoft::WRL::ComPtr<IDCompositionEffectGroup>& opacity);

    /** @brief Upload a passive raster overlay once, independently of browser opacity. */
    [[nodiscard]] Microsoft::WRL::ComPtr<IDCompositionVisual> MakeOverlay(const SkImage& image);

    /**
     * @brief Detach a browser before disposing of its host window.
     * @param visual Visual previously attached by Append.
     */
    void Remove(IDCompositionVisual* visual) noexcept;

    /**
     * @brief Submit the current visuals and clips to the desktop compositor.
     * @return True when the native device accepted the transaction.
     */
    [[nodiscard]] bool Commit() const noexcept;

private:

    /**
     * @brief Native device owning the visual-only composition transaction.
     */
    Microsoft::WRL::ComPtr<IDCompositionDevice> device_;

    /**
     * @brief Attachment of the visual tree to the layered HWND.
     */
    Microsoft::WRL::ComPtr<IDCompositionTarget> target_;

    /**
     * @brief Root retaining the currently attached browser visuals.
     */
    Microsoft::WRL::ComPtr<IDCompositionVisual> root_;
    int clip_width_ = 0, clip_height_ = 0;
    float clip_radius_ = 0;

    Microsoft::WRL::ComPtr<IDCompositionSurfaceFactory> surfaces_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> upload_;
};

}
#endif

#endif
