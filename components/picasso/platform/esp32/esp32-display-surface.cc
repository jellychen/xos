/**
 * @file esp32-display-surface.cc
 * @brief Presents RGB565 frames through the ESP32 application's panel callback.
 */

#include "esp32-display-surface.h"
#include "../../core/failure.h"

#include <stdexcept>

namespace XOS::Picasso {

/**
 * @brief Validates the panel transfer dimensions and borrowed staging buffer.
 * @param width Number of pixels per transfer row.
 * @param height Number of rows.
 * @param transfer Borrowed RGB565 memory.
 * @param context Optional driver data.
 * @param submit Synchronous transfer callback.
 */
Esp32DisplaySurface::Esp32DisplaySurface(
    int                      width,
    int                      height,
    std::span<std::uint16_t> transfer,
    void*                    context,
    Submit                   submit)
    : width_(width), height_(height), transfer_(transfer), context_(context), submit_(submit) {
    if (width <= 0 || height <= 0 || submit == nullptr ||
        static_cast<std::size_t>(height) > transfer.size() / static_cast<std::size_t>(width)) {
        Detail::Fail<std::invalid_argument>("Picasso ESP32 display transfer is invalid");
    }
    transfer_ = transfer.first(static_cast<std::size_t>(width) * height);
}

/**
 * @brief Reads the dimensions configured for this panel transfer.
 * @return Width and height in pixels.
 */
std::pair<int, int> Esp32DisplaySurface::PixelSize() const {
    return {width_, height_};
}

/**
 * @brief Reports how presentation pixels are packed.
 * @return Pixel format for current output.
 */
std::optional<PixelFormat> Esp32DisplaySurface::OutputFormat() const noexcept {
    return PixelFormat::RGB565;
}

/**
 * @brief Resolves the output stride in bytes.
 * @return Distance between output rows.
 */
std::optional<std::size_t> Esp32DisplaySurface::OutputRowBytes() const {
    return static_cast<std::size_t>(width_) * sizeof(std::uint16_t);
}

/**
 * @brief Converts native canvas pixels to RGB565 in the caller's buffer and invokes the driver.
 * @param image Frame image matching the transfer extent.
 */
void Esp32DisplaySurface::Present(const Image& image) {
    auto bytes =
        std::span(reinterpret_cast<std::uint8_t*>(transfer_.data()), transfer_.size_bytes());
    image.CopyTo({bytes, width_, height_, 0, PixelFormat::RGB565});
    submit_(context_, transfer_, width_, height_);
}

}
