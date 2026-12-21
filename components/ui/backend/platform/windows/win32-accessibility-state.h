/**
 * @file win32-accessibility-state.h
 * @brief Groups native accessibility identities under one live Win32 fragment.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_ACCESSIBILITY_STATE_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_ACCESSIBILITY_STATE_H

#include <cstdint>
#include <map>
#include <memory>

#include <windows.h>

namespace XOS::UI {
class Element;
class Window;
}

namespace XOS::UI::Detail {

class Win32AccessibilityProvider;

/**
 * @brief UI-thread-only data shared with native handles retained outside the scene.
 */
struct Win32AccessibilityState {
    /**
     * @brief Owning window, invalidated without extending its lifetime.
     */
    std::weak_ptr<Window> window_;

    /**
     * @brief Original HWND used for provider coordinate conversion.
     */
    HWND handle_ = nullptr;

    /**
     * @brief Thread owning both the native scene and the provider apartment.
     */
    DWORD thread_ = 0;

    /**
     * @brief Borrowed root provider while the window's adapter is attached.
     */
    Win32AccessibilityProvider* root_ = nullptr;

    /**
     * @brief Stable per-element identifiers that avoid reliance on recycled addresses.
     */
    std::map<std::weak_ptr<Element>, std::uint64_t, std::owner_less<>> element_ids_;

    /**
     * @brief Next nonzero serial assigned within this fragment.
     */
    std::uint64_t next_id_ = 1;
};

}

#endif
