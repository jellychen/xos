/**
 * @file window-surface.h
 * @brief Platform-neutral presentation boundary for a CPU canvas.
 */

#ifndef XOS_PICASSO_CORE_WINDOW_SURFACE_H
#define XOS_PICASSO_CORE_WINDOW_SURFACE_H

#include "../images/image.h"

#include <optional>
#include <utility>

namespace XOS::Picasso {

/**
 * @brief Adapts a native window or GUI toolkit surface without involving it in draw calls.
 * @details A Canvas borrows the adapter. Present is invoked only by explicit submission.
 */
class WindowSurface {
public:

    /**
     * @brief Destroys the platform adapter.
     */
    virtual ~WindowSurface() = default;

    /**
     * @brief Reads the drawable device-pixel extent of the current window.
     * @return Width and height in pixels.
     */
    [[nodiscard]] virtual std::pair<int, int> PixelSize() const = 0;

    /**
     * @brief Reports the output encoding if fixed or known by this adapter.
     * @return Output format, or no value for a dynamically negotiated layout.
     */
    [[nodiscard]] virtual std::optional<PixelFormat> OutputFormat() const noexcept {
        return std::nullopt;
    }

    /**
     * @brief Reports the external byte stride if fixed by the host.
     * @return Row stride, or no value if it can vary per frame.
     */
    [[nodiscard]] virtual std::optional<std::size_t> OutputRowBytes() const {
        return std::nullopt;
    }

    /**
     * @brief Reports physical subpixel arrangement if known by the host.
     * @return Display subpixel order or UNKNOWN.
     */
    [[nodiscard]] virtual SubpixelOrder DisplaySubpixelOrder() const noexcept {
        return SubpixelOrder::UNKNOWN;
    }

    /**
     * @brief Presents the supplied CPU-rendered image to the window.
     * @param image Frame pixels borrowed until this call returns.
     */
    virtual void Present(const Image& image) = 0;
};

}

#endif
