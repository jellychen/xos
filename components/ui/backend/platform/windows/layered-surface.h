/**
 * @file layered-surface.h
 * @brief Owns the native backing for a per-pixel-alpha Win32 window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_LAYERED_SURFACE_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_LAYERED_SURFACE_H

#include "include/core/SkRefCnt.h"

#include <windows.h>

namespace XOS::UI::Detail {

/**
 * @brief Shares a top-down BGRA DIB between Skia and the window compositor.
 */
class LayeredSurface final : public SkRefCnt {
public:

    /**
     * @brief Allocate a bitmap and select it into a memory device context.
     * @param width Bitmap width in physical pixels.
     * @param height Bitmap height in physical pixels.
     */
    LayeredSurface(int width, int height);

    /**
     * @brief Release the context and bitmap on the UI thread.
     */
    ~LayeredSurface() override;

    /**
     * @brief Borrow the native bitmap's writable pixels.
     * @return Pixels with four bytes per pixel, or null on allocation failure.
     */
    [[nodiscard]] void* GetPixels() const noexcept;

    /**
     * @brief Compose the bitmap over the desktop at the current window bounds.
     * @param window Live layered window with the same dimensions as the bitmap.
     * @param damage Region requiring a repaint.
     * @return True when the window compositor accepted the frame.
     */
    [[nodiscard]] bool Present(HWND window, const RECT* damage = nullptr) const noexcept;

    /**
     * @brief Copy premultiplied client pixels to a DWM-extended native window.
     * @param destination Window paint DC clipped to its current invalid region.
     * @return True when GDI copied the buffer.
     */
    [[nodiscard]] bool Blit(HDC destination) const noexcept;

private:

    /**
     * @brief Physical dimensions of the bitmap.
     */
    SIZE size_{};

    /**
     * @brief Memory device context used as the compositor source.
     */
    HDC dc_ = nullptr;

    /**
     * @brief Owned top-down native bitmap.
     */
    HBITMAP bitmap_ = nullptr;

    /**
     * @brief Previous context bitmap restored during destruction.
     */
    HGDIOBJ previous_ = nullptr;

    /**
     * @brief Writable pixel storage owned by the bitmap.
     */
    void* pixels_ = nullptr;
};

}

#endif
