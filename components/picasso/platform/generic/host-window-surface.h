/**
 * @file host-window-surface.h
 * @brief Direct frame delivery to application and embedded display drivers.
 */

#ifndef XOS_PICASSO_PLATFORM_GENERIC_HOST_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_GENERIC_HOST_WINDOW_SURFACE_H

#include "../platform.h"
#include "../../core/failure.h"

#include <stdexcept>

namespace XOS::Picasso::Detail {

/**
 * @brief Exposes a packed frame to a synchronous host without a conversion buffer.
 * @details The driver owns its context. The callback borrows the canvas pixels only
 * during submission, including when the host is a WebAssembly import.
 */
class HostWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Captures the configured extent and host submission function.
     * @param window Host context, dimensions in pixels and required callback.
     * @throws std::invalid_argument If a dimension is negative or the callback is missing.
     */
    explicit HostWindowSurface(const NativeWindow& window)
        : size_(window.width_, window.height_),
          context_(window.surface_),
          present_(window.present_) {
        if (!present_ || size_.first < 0 || size_.second < 0) {
            Fail<std::invalid_argument>("Picasso requires a host callback and valid dimensions");
        }
    }

    /**
     * @brief Reads the dimensions supplied by the host.
     * @return Fixed width and height in pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override {
        return size_;
    }

    /**
     * @brief Reports the representation consumed by the callback.
     * @return Native-endian premultiplied ARGB words.
     */
    [[nodiscard]] std::optional<PixelFormat> OutputFormat() const noexcept override {
        return PixelFormat::ARGB32_PREMULTIPLIED;
    }

    /**
     * @brief Reports the packed stride of the canvas backing store.
     * @return Visible bytes per row.
     */
    [[nodiscard]] std::optional<std::size_t> OutputRowBytes() const override {
        return static_cast<std::size_t>(size_.first) * sizeof(std::uint32_t);
    }

    /**
     * @brief Delivers the current frame without retaining any pixels.
     * @param image Borrowed backing raster of the owning canvas.
     */
    void Present(const Image& image) override {
        present_(context_, image);
    }

private:

    /**
     * @brief Configured pixel extent.
     */
    std::pair<int, int> size_;

    /**
     * @brief Opaque host state borrowed for the adapter lifetime.
     */
    void* context_;

    /**
     * @brief Synchronous frame receiver.
     */
    decltype(NativeWindow::present_) present_;
};

}

#endif
