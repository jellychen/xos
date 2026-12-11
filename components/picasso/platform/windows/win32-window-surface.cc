/**
 * @file win32-window-surface.cc
 * @brief Uses a Win32 device context to display a native CPU raster.
 */

#include "win32-window-surface.h"
#include "../../core/failure.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <stdexcept>

namespace XOS::Picasso {

/**
 * @brief Stores a borrowed native window handle.
 * @param window HWND represented as void*.
 */
Win32WindowSurface::Win32WindowSurface(void* window) : window_(window) {
    if (window_ == nullptr) {
        Detail::Fail<std::invalid_argument>("Picasso requires a Win32 window handle");
    }
}

/**
 * @brief Queries the current client rectangle.
 * @return Width and height in client pixels.
 */
std::pair<int, int> Win32WindowSurface::PixelSize() const {
    RECT rectangle{};
    if (!GetClientRect(static_cast<HWND>(window_), &rectangle)) {
        Detail::Fail<std::runtime_error>("Picasso could not query the Win32 client rectangle");
    }
    return {
        static_cast<int>(rectangle.right - rectangle.left),
        static_cast<int>(rectangle.bottom - rectangle.top)};
}

/**
 * @brief Presents a software frame through a top-down Win32 bitmap.
 * @param image Current frame in native premultiplied ARGB layout.
 */
void Win32WindowSurface::Present(const Image& image) {
    if (image.Pixels().empty()) {
        return;
    }
    const auto window = static_cast<HWND>(window_);
    const auto device = GetDC(window);
    if (device == nullptr) {
        Detail::Fail<std::runtime_error>("Picasso could not acquire the window device context");
    }

    /*
     * BI_RGB is native BGRA byte order on Windows. A negative height selects
     * top-down storage so the frame can be submitted without copying rows.
     */
    BITMAPINFO format{};
    format.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    format.bmiHeader.biWidth       = image.Width();
    format.bmiHeader.biHeight      = -image.Height();
    format.bmiHeader.biPlanes      = 1;
    format.bmiHeader.biBitCount    = 32;
    format.bmiHeader.biCompression = BI_RGB;
    const int result               = StretchDIBits(
        device,
        0,
        0,
        image.Width(),
        image.Height(),
        0,
        0,
        image.Width(),
        image.Height(),
        image.Pixels().data(),
        &format,
        DIB_RGB_COLORS,
        SRCCOPY);
    ReleaseDC(window, device);
    if (result == GDI_ERROR) {
        Detail::Fail<std::runtime_error>("Picasso could not present the Win32 raster");
    }
}

}
