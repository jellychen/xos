/**
 * @file harmony-window-surface.h
 * @brief HarmonyOS CPU presentation through a native window buffer queue.
 */

#ifndef XOS_PICASSO_PLATFORM_HARMONY_HARMONY_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_HARMONY_HARMONY_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Presents CPU pixels to an already configured HarmonyOS native window.
 * @details The host controls the window geometry and CPU-write buffer usage.
 * Call Resize after the host changes geometry, on the native window's owning thread.
 */
class HarmonyWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Binds the host's native window and its current extent.
     * @param window Borrowed OHNativeWindow pointer.
     * @param width Current device-pixel width.
     * @param height Current device-pixel height.
     */
    HarmonyWindowSurface(void* window, int width, int height);

    /**
     * @brief Updates the expected drawable extent after a host resize.
     * @param width New device-pixel width.
     * @param height New device-pixel height.
     */
    void Resize(int width, int height);

    /**
     * @brief Reads the configured drawable extent.
     * @return Width and height in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Waits for a CPU-write buffer and submits the converted frame.
     * @param image Native raster with the configured dimensions.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Borrowed native window handle kept alive by the host until destruction.
     */
    void* window_;

    /**
     * @brief Configured drawable width in pixels.
     */
    int width_ = 0;

    /**
     * @brief Configured drawable height in pixels.
     */
    int height_ = 0;
};

}

#endif
