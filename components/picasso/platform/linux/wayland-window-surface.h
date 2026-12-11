/**
 * @file wayland-window-surface.h
 * @brief Wayland shared-memory presentation for a client-configured surface.
 */

#ifndef XOS_PICASSO_PLATFORM_LINUX_WAYLAND_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_LINUX_WAYLAND_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Presents premultiplied CPU rasters using released Wayland SHM buffers.
 * @details The host owns and configures the surface role, acknowledges configure
 * events, and dispatches Wayland events on the same thread as the adapter.
 */
class WaylandWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Binds an existing configured Wayland surface.
     * @param shm Borrowed wl_shm proxy.
     * @param surface Borrowed wl_surface proxy.
     * @param width Buffer width in device pixels.
     * @param height Buffer height in device pixels.
     * @param scale Positive integer buffer scale supplied by the host.
     */
    WaylandWindowSurface(void* shm, void* surface, int width, int height, int scale = 1);

    /**
     * @brief Destroys the client buffers and releases their process mappings.
     */
    ~WaylandWindowSurface() override;

    /**
     * @brief Changes the drawable extent after the host acknowledges a configure event.
     * @param width New buffer width in pixels.
     * @param height New buffer height in pixels.
     * @param scale New integer buffer scale.
     */
    void Resize(int width, int height, int scale = 1);

    /**
     * @brief Reports access to a released buffer or space to allocate another.
     * @return Whether a subsequent nonempty frame can be submitted without waiting.
     */
    [[nodiscard]] bool CanPresent() const noexcept;

    /**
     * @brief Returns current buffer dimensions.
     * @return Width and height in device pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Copies and commits a CPU frame using a free shared memory buffer.
     * @param image Native raster matching the current buffer size.
     * @throws std::runtime_error If all presentation buffers are still busy.
     */
    void Present(const Image& image) override;

private:

    class State;

    /**
     * @brief Wayland connection state and buffers managed on the host event thread.
     */
    std::unique_ptr<State> state_;
};

}

#endif
