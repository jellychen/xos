/**
 * @file web-canvas-surface.h
 * @brief Browser Canvas 2D presentation of a CPU-rendered frame.
 */

#ifndef XOS_PICASSO_PLATFORM_EMSCRIPTEN_WEB_CANVAS_SURFACE_H
#define XOS_PICASSO_PLATFORM_EMSCRIPTEN_WEB_CANVAS_SURFACE_H

#include "../../core/window-surface.h"

#include <string>
#include <vector>

namespace XOS::Picasso {

/**
 * @brief Presents a software raster to an existing HTML canvas on its owning thread.
 * @details Resizes are detected from the backing width and height, independent of CSS size.
 */
class WebCanvasSurface final : public WindowSurface {
public:

    /**
     * @brief Copies the selector so the caller may release its string after creation.
     * @param selector CSS selector or null for the module canvas and then #canvas.
     */
    explicit WebCanvasSurface(const char* selector = nullptr);

    /**
     * @brief Reads the current backing extent of the browser canvas.
     * @return Width and height in pixels.
     * @throws std::runtime_error When the selector cannot resolve a canvas.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Reports the pixel layout required by ImageData.
     * @return Straight-alpha RGBA bytes.
     */
    [[nodiscard]] std::optional<PixelFormat> OutputFormat() const noexcept override;

    /**
     * @brief Converts and submits an entire frame to the 2D context.
     * @param image Current premultiplied raster.
     * @throws std::runtime_error If the canvas or its 2D context is unavailable.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Copied CSS selector, empty for the module default.
     */
    std::string selector_;

    /**
     * @brief Reusable packed conversion buffer for the visible pixels.
     */
    std::vector<std::uint8_t> rgba_;
};

}

#endif
