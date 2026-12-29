/**
 * @file layered-surface.cc
 * @brief Allocates and presents a Win32 per-pixel-alpha backing.
 */

#include "layered-surface.h"

namespace XOS::UI::Detail {

/**
 * @brief Create a top-down 32-bit native bitmap and its memory device context.
 * @param width Bitmap width in physical pixels.
 * @param height Bitmap height in physical pixels.
 */
LayeredSurface::LayeredSurface(int width, int height) : size_{width, height} {
    if (width <= 0 || height <= 0) {
        return;
    }
    dc_ = CreateCompatibleDC(nullptr);
    if (!dc_) {
        return;
    }
    BITMAPINFO bitmap{};
    bitmap.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bitmap.bmiHeader.biWidth       = width;
    bitmap.bmiHeader.biHeight      = -height;
    bitmap.bmiHeader.biPlanes      = 1;
    bitmap.bmiHeader.biBitCount    = 32;
    bitmap.bmiHeader.biCompression = BI_RGB;
    void* pixels                   = nullptr;
    bitmap_ = CreateDIBSection(dc_, &bitmap, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (bitmap_) {
        previous_ = SelectObject(dc_, bitmap_);
        if (previous_ && previous_ != HGDI_ERROR) {
            pixels_ = pixels;
        }
    }
}

/**
 * @brief Deselect and destroy the bitmap and memory device context.
 */
LayeredSurface::~LayeredSurface() {
    if (dc_) {
        if (previous_ && previous_ != HGDI_ERROR) {
            SelectObject(dc_, previous_);
        }
        DeleteDC(dc_);
    }
    if (bitmap_) {
        DeleteObject(bitmap_);
    }
}

/**
 * @brief Borrow writable top-down BGRA pixels.
 * @return Pixels, or null when a usable bitmap could not be allocated.
 */
void* LayeredSurface::GetPixels() const noexcept {
    return pixels_;
}

/**
 * @brief Have Win32 blend the full premultiplied bitmap into the window.
 * @param window Layered window to present to.
 * @param damage Region requiring a repaint.
 * @return True when the compositor accepted the current frame.
 */
bool LayeredSurface::Present(HWND window, const RECT* damage) const noexcept {
    if (!pixels_ || !window) {
        return false;
    }
    const POINT                   origin{};
    const BLENDFUNCTION           blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    const UPDATELAYEREDWINDOWINFO update{
        sizeof(UPDATELAYEREDWINDOWINFO),
        nullptr,
        nullptr,
        &size_,
        dc_,
        &origin,
        0,
        &blend,
        ULW_ALPHA | ULW_EX_NORESIZE,
        damage,
    };
    return UpdateLayeredWindowIndirect(window, &update) != FALSE;
}

/**
 * @brief Copy the existing 32-bit bitmap without flattening its alpha against a solid fill.
 * @param destination Borrowed native paint DC.
 * @return True when the copy was accepted.
 */
bool LayeredSurface::Blit(HDC destination) const noexcept {
    return pixels_ && destination &&
           BitBlt(destination, 0, 0, size_.cx, size_.cy, dc_, 0, 0, SRCCOPY) != FALSE;
}

}
