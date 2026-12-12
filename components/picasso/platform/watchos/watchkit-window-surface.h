/**
 * @file watchkit-window-surface.h
 * @brief WatchKit presentation of CPU frames.
 */

#ifndef XOS_PICASSO_PLATFORM_WATCHOS_WATCHKIT_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_WATCHOS_WATCHKIT_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Publishes snapshots to a host-owned WKInterfaceImage on the main thread.
 * @details The host supplies the physical extent and keeps the image control alive.
 */
class WatchKitWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Binds an existing image control.
     * @param control Borrowed WKInterfaceImage bridged to void*.
     * @param width Drawable pixel width.
     * @param height Drawable pixel height.
     */
    WatchKitWindowSurface(void* control, int width, int height);

    /**
     * @brief Reads the configured physical extent.
     * @return Width and height in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Submits a retained snapshot to WatchKit.
     * @param image Native frame matching the configured extent.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Image control borrowed from the current interface controller.
     */
    void* control_;

    /**
     * @brief Drawable size in pixels supplied by the host.
     */
    std::pair<int, int> size_;
};

}

#endif
