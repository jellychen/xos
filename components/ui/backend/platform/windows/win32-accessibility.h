/**
 * @file win32-accessibility.h
 * @brief Owns a Windows UI Automation fragment for the Skia client area.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_ACCESSIBILITY_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_ACCESSIBILITY_H

#include <memory>

#include <windows.h>

namespace XOS::UI {
class Window;
}

namespace XOS::UI::Detail {

class Win32AccessibilityProvider;

/**
 * @brief Publishes one live window's semantic tree on its owning COM apartment.
 */
class Win32Accessibility final {
public:

    /**
     * @brief Initialize the provider and establish STA access to the scene.
     * @param handle Native client window hosting the fragment.
     * @param window Weak owner whose live client supplies accessibility metadata.
     */
    Win32Accessibility(HWND handle, std::weak_ptr<Window> window) noexcept;

    /**
     * @brief Invalidate retained providers and balance initialization on the UI thread.
     */
    ~Win32Accessibility();

    /**
     * @brief Determine whether WM_GETOBJECT requests this window's UI Automation fragment.
     * @param lParam Original window message value.
     * @return True for the UI Automation root object identifier.
     */
    [[nodiscard]] static bool HandlesRequest(LPARAM lParam) noexcept;

    /**
     * @brief Answer a native request for this window's UI Automation fragment.
     * @param handle Current native window.
     * @param wParam Original window message word.
     * @param lParam Original window message data.
     * @return Native result, or zero if the apartment could not host a provider.
     */
    [[nodiscard]] LRESULT Respond(HWND handle, WPARAM wParam, LPARAM lParam) const noexcept;

    /**
     * @brief Notify registered UI Automation clients after the scene focus settles.
     */
    void NotifyFocusChanged() const noexcept;

    /**
     * @brief Invalidate the fragment's children for listening clients.
     */
    void NotifyTreeChanged() const noexcept;

private:

    /**
     * @brief Owned fragment root with one COM reference, or null while unavailable.
     */
    Win32AccessibilityProvider* root_ = nullptr;

    /**
     * @brief Whether the accessibility adapter must balance apartment initialization.
     */
    bool initialized_ = false;
};

}

#endif
