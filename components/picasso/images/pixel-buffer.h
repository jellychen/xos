/**
 * @file pixel-buffer.h
 * @brief Borrowed, potentially strided CPU pixel storage.
 */

#ifndef XOS_PICASSO_IMAGES_PIXEL_BUFFER_H
#define XOS_PICASSO_IMAGES_PIXEL_BUFFER_H

#include "subpixel-order.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Picasso {

/**
 * @brief Defines channel order and alpha representation in external pixel storage.
 */
enum class PixelFormat {
    /**
     * @brief Native-endian premultiplied 0xAARRGGBB words.
     */
    ARGB32_PREMULTIPLIED,

    /**
     * @brief Blue, green, red, and premultiplied alpha bytes in memory order.
     */
    BGRA8888_PREMULTIPLIED,

    /**
     * @brief Red, green, blue, and premultiplied alpha bytes in memory order.
     */
    RGBA8888_PREMULTIPLIED,

    /**
     * @brief Red, green, blue, and straight alpha bytes in memory order.
     */
    RGBA8888,

    /**
     * @brief Red, green, blue and one unused byte in memory order.
     */
    RGBX8888,

    /**
     * @brief Three opaque red, green, and blue bytes in memory order.
     */
    RGB888,

    /**
     * @brief Native-endian 16-bit opaque red 5, green 6, blue 5 words.
     */
    RGB565,

    /**
     * @brief Single alpha byte with black color channels.
     */
    A8,
};

/**
 * @brief Non-owning description of a writable top-down pixel buffer.
 */
struct PixelBuffer {
    /**
     * @brief Borrowed memory containing the complete externally formatted raster.
     */
    std::span<std::uint8_t> bytes_;

    /**
     * @brief Visible width in pixels.
     */
    int width_ = 0;

    /**
     * @brief Visible height in pixels.
     */
    int height_ = 0;

    /**
     * @brief Byte distance between rows, or zero for tightly packed storage.
     */
    std::size_t stride_ = 0;

    /**
     * @brief External pixel format used to interpret the bytes.
     */
    PixelFormat format_ = PixelFormat::ARGB32_PREMULTIPLIED;

    /**
     * @brief Optional physical display subpixel order supplied with the storage.
     */
    SubpixelOrder subpixel_order_ = SubpixelOrder::UNKNOWN;

    /**
     * @brief Resolves and validates the buffer's external stride.
     * @return Number of bytes between adjacent row starts.
     */
    [[nodiscard]] std::size_t RowBytes() const;
};

}

#endif
