/**
 * @file haiku-window-surface.h
 * @brief Haiku Interface Kit presentation for a borrowed view.
 */

#ifndef XOS_PICASSO_PLATFORM_HAIKU_HAIKU_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_HAIKU_HAIKU_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

#include <memory>

class BBitmap;
class BView;

namespace XOS::Picasso {

/**
 * @brief Presents CPU frames to an attached Haiku view using a reusable bitmap.
 * @details Keep the view alive and its looper locked when creating or flushing a canvas.
 */
class HaikuWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Borrows an Interface Kit view in its local coordinate system.
     * @param view Application-owned BView pointer.
     * @throws std::invalid_argument If the view is null.
     */
    explicit HaikuWindowSurface(void* view);

    /**
     * @brief Releases the cached bitmap while leaving the host view intact.
     */
    ~HaikuWindowSurface() override;

    /**
     * @brief Queries the inclusive bounds of the current view.
     * @return Backing pixel extent, or zero dimensions for invalid bounds.
     * @throws std::length_error If the extent exceeds the raster coordinate range.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Draws an opaque frame synchronously in the current view clip.
     * @param image Borrowed CPU frame. Translucent pixels are flattened over black.
     * @throws std::runtime_error If the system bitmap cannot be allocated or mapped.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Borrowed destination controlled by the application looper.
     */
    ::BView* view_;

    /**
     * @brief Reusable bitmap owned exclusively by this presentation adapter.
     */
    std::unique_ptr<::BBitmap> bitmap_;
};

}

#endif
