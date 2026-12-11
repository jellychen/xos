/**
 * @file appkit-window-surface.h
 * @brief AppKit presentation adapter for an existing dedicated view.
 */

#ifndef XOS_PICASSO_PLATFORM_MACOS_APPKIT_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_MACOS_APPKIT_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Presents CPU frames as layer contents of an AppKit NSView.
 * @details Pass a dedicated view and keep it alive while using the adapter.
 * Creation, size queries and presentation must run on the AppKit main thread.
 */
class AppKitWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Binds an existing AppKit view.
     * @param view Borrowed NSView pointer bridged as void*.
     */
    explicit AppKitWindowSurface(void* view);

    /**
     * @brief Reads the view bounds in backing pixels.
     * @return Width and height in device pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Copies the CPU raster into a Core Graphics image and presents it.
     * @param image Frame image of the current backing size.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Borrowed NSView.
     */
    void* view_;
};

}

#endif
