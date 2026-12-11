/**
 * @file pixel-export.cc
 * @brief Writes native premultiplied pixels into display and encoded image layouts.
 */

#include "pixel-export.h"

#include <algorithm>
#include <cstring>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Recovers a straight channel from a premultiplied channel.
 * @param channel Premultiplied color channel.
 * @param alpha Pixel opacity.
 * @return Straight color channel, or zero at zero alpha.
 */
unsigned Unpremultiply(unsigned channel, unsigned alpha) noexcept {
    return alpha == 0 ? 0 : std::min(255u, (channel * 255u + alpha / 2u) / alpha);
}

}

/**
 * @brief Stores native, byte-ordered, or reduced-color output pixels.
 * @param destination Writable pixel bytes.
 * @param pixel Native premultiplied ARGB word.
 * @param format Output layout.
 */
void StorePixel(std::uint8_t* destination, std::uint32_t pixel, PixelFormat format) noexcept {
    const unsigned alpha = pixel >> 24;
    const unsigned red   = (pixel >> 16) & 255;
    const unsigned green = (pixel >> 8) & 255;
    const unsigned blue  = pixel & 255;
    switch (format) {
    case PixelFormat::ARGB32_PREMULTIPLIED: std::memcpy(destination, &pixel, sizeof(pixel)); return;
    case PixelFormat::BGRA8888_PREMULTIPLIED:
        destination[0] = static_cast<std::uint8_t>(blue);
        destination[1] = static_cast<std::uint8_t>(green);
        destination[2] = static_cast<std::uint8_t>(red);
        destination[3] = static_cast<std::uint8_t>(alpha);
        return;
    case PixelFormat::RGBA8888_PREMULTIPLIED:
        destination[0] = static_cast<std::uint8_t>(red);
        destination[1] = static_cast<std::uint8_t>(green);
        destination[2] = static_cast<std::uint8_t>(blue);
        destination[3] = static_cast<std::uint8_t>(alpha);
        return;
    case PixelFormat::RGBA8888:
        destination[0] = static_cast<std::uint8_t>(Unpremultiply(red, alpha));
        destination[1] = static_cast<std::uint8_t>(Unpremultiply(green, alpha));
        destination[2] = static_cast<std::uint8_t>(Unpremultiply(blue, alpha));
        destination[3] = static_cast<std::uint8_t>(alpha);
        return;
    case PixelFormat::RGB888:
        destination[0] = static_cast<std::uint8_t>(red);
        destination[1] = static_cast<std::uint8_t>(green);
        destination[2] = static_cast<std::uint8_t>(blue);
        return;
    case PixelFormat::RGBX8888:
        destination[0] = static_cast<std::uint8_t>(red);
        destination[1] = static_cast<std::uint8_t>(green);
        destination[2] = static_cast<std::uint8_t>(blue);
        destination[3] = 255;
        return;
    case PixelFormat::RGB565: {
        /*
         * A format without alpha displays premultiplied RGB over black.
         */
        const auto packed = static_cast<std::uint16_t>(
            (((red * 31u + 127u) / 255u) << 11) | (((green * 63u + 127u) / 255u) << 5) |
            ((blue * 31u + 127u) / 255u));
        std::memcpy(destination, &packed, sizeof(packed));
        return;
    }
    case PixelFormat::A8: destination[0] = static_cast<std::uint8_t>(alpha); return;
    }
}

}
