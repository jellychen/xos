/**
 * @file win32-composition.h
 * @brief Shares one DirectComposition visual tree per browser host window.
 */

#ifndef NXR_UI_PLATFORM_BACKEND_WINDOWS_WIN32_COMPOSITION_H
#define NXR_UI_PLATFORM_BACKEND_WINDOWS_WIN32_COMPOSITION_H

#if defined(NXR_UI_WEBVIEW2)
#include <windows.h>
#include <dcomp.h>
#include <wrl/client.h>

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

    /**
     * @brief Create a viewport visual and its whole-document opacity effect.
     * @param visual Owned result slot for the viewport.
     * @param opacity Owned result slot for its effect group.
     * @return True when the visual is attached to the window's tree.
     */
    [[nodiscard]] bool Append(
        Microsoft::WRL::ComPtr<IDCompositionVisual>&      visual,
        Microsoft::WRL::ComPtr<IDCompositionEffectGroup>& opacity);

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
};

}
#endif

#endif
