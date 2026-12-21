/**
 * @file win32-wheel-settings.h
 * @brief Stores the Win32 scroll wheel preferences for a window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_WHEEL_SETTINGS_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_WHEEL_SETTINGS_H

#include "backend/pointer-event.h"

#include <optional>
#include <windows.h>

namespace XOS::UI::Detail {

/**
 * @brief Caches system preferences and converts Win32 wheel reports without another system query.
 */
class Win32WheelSettings final {
public:

    /**
     * @brief Create a wheel policy with the standard Win32 defaults or explicit preferences.
     * @param lines Vertical lines per detent or WHEEL_PAGESCROLL.
     * @param characters Horizontal characters per detent or WHEEL_PAGESCROLL.
     */
    explicit Win32WheelSettings(UINT lines = 3, UINT characters = 3) noexcept;

    /**
     * @brief Refresh the native scroll amount for each axis independently.
     */
    void Refresh() noexcept;

    /**
     * @brief Convert signed fractional detents to a portable wheel event.
     * @param message WM_MOUSEWHEEL or WM_MOUSEHWHEEL.
     * @param parameter Native wheel payload containing the signed delta.
     * @param x Pointer x position in logical client pixels.
     * @param y Pointer y position in logical client pixels.
     * @return Translated scroll, or no event when that axis or delta is zero.
     */
    [[nodiscard]] std::optional<PointerEvent>
    Translate(UINT message, WPARAM parameter, float x, float y) const noexcept;

private:

    /**
     * @brief Native vertical line count for one detent, or the page sentinel.
     */
    UINT lines_;

    /**
     * @brief Native horizontal character count for one detent, or the page sentinel.
     */
    UINT characters_;
};

}

#endif
