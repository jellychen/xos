/**
 * @file win32-composition.cc
 * @brief Manages the native visual transaction for layered WebViews.
 */

#include "win32-composition.h"

#if defined(NXR_UI_WEBVIEW2)
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Attach a visual-only desktop composition device to the window.
 * @param window Live same-process HWND.
 * @return True when the root visual was submitted.
 */
bool Win32Composition::Start(HWND window) {
    // WebView2 owns the browser surfaces, so this device allocates only visuals and effects.
    return SUCCEEDED(DCompositionCreateDevice2(
               nullptr,
               __uuidof(IDCompositionDevice),
               reinterpret_cast<void**>(device_.GetAddressOf()))) &&
           SUCCEEDED(device_->CreateTargetForHwnd(window, TRUE, target_.GetAddressOf())) &&
           SUCCEEDED(device_->CreateVisual(root_.GetAddressOf())) &&
           SUCCEEDED(target_->SetRoot(root_.Get())) && Commit();
}

/**
 * @brief Create an independent viewport under the shared window visual.
 * @param visual Owned result slot for the viewport.
 * @param opacity Owned result slot for its alpha effect.
 * @return True when the window's tree owns the viewport.
 */
bool Win32Composition::Append(
    Microsoft::WRL::ComPtr<IDCompositionVisual>&      visual,
    Microsoft::WRL::ComPtr<IDCompositionEffectGroup>& opacity) {
    Microsoft::WRL::ComPtr<IDCompositionVisual>      child;
    Microsoft::WRL::ComPtr<IDCompositionEffectGroup> effect;
    if (FAILED(device_->CreateVisual(child.GetAddressOf())) ||
        FAILED(device_->CreateEffectGroup(effect.GetAddressOf())) ||
        FAILED(child->SetEffect(effect.Get())) ||
        FAILED(root_->AddVisual(child.Get(), TRUE, nullptr))) {
        return false;
    }
    visual  = std::move(child);
    opacity = std::move(effect);
    return true;
}

/**
 * @brief Release the window tree's reference to a retired viewport.
 * @param visual Browser visual owned by this tree.
 */
void Win32Composition::Remove(IDCompositionVisual* visual) noexcept {
    if (SUCCEEDED(root_->RemoveVisual(visual))) {
        static_cast<void>(Commit());
    }
}

/**
 * @brief Publish pending visual properties and attachment changes.
 * @return True if the device accepted the transaction.
 */
bool Win32Composition::Commit() const noexcept {
    return SUCCEEDED(device_->Commit());
}

}
#endif
