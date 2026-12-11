/**
 * @file x11-window-surface.h
 * @brief X11 presentation adapter for a TrueColor window.
 */

#ifndef XOS_PICASSO_PLATFORM_LINUX_X11_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_LINUX_X11_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Presents CPU frames to an existing X11 window.
 * @details The display connection and window must outlive this adapter.
 * Use it on the thread owning the connection or synchronize Xlib calls externally.
 */
class X11WindowSurface final : public WindowSurface {
public:

    /**
     * @brief Binds a borrowed Xlib connection and drawable.
     * @param display Xlib Display pointer represented as void*.
     * @param window Xlib Window ID.
     */
    X11WindowSurface(void* display, unsigned long window);

    /**
     * @brief Reports the current window's drawable extent.
     * @return Width and height in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Converts the frame to the window visual and sends it to the X server.
     * @param image CPU frame matching the drawable.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Borrowed X11 display connection that owns the window resource.
     */
    void* display_;

    /**
     * @brief X11 drawable resource ID.
     */
    unsigned long window_;
};

}

#endif
