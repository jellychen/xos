/**
 * @file win32-window-surface.h
 * @brief Win32 presentation adapter for an existing window's client area.
 */

#ifndef XOS_PICASSO_PLATFORM_WINDOWS_WIN32_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_WINDOWS_WIN32_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Presents CPU frames through the native Win32 client device context.
 * @details The HWND must outlive the adapter. Native presentation treats pixels as opaque.
 */
class Win32WindowSurface final : public WindowSurface {
public:

    /**
     * @brief Binds an existing native window.
     * @param window Borrowed HWND represented as void*.
     */
    explicit Win32WindowSurface(void* window);

    /**
     * @brief Returns the current client-area dimensions.
     * @return Width and height in device pixels for a DPI-aware process.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Copies a top-down CPU raster into the window client area.
     * @param image Frame image of the current client size.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Borrowed window handle.
     */
    void* window_;
};

}

#endif
