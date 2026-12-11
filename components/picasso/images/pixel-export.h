/**
 * @file pixel-export.h
 * @brief Shared conversion from native ARGB to external pixels.
 */

#ifndef XOS_PICASSO_IMAGES_PIXEL_EXPORT_H
#define XOS_PICASSO_IMAGES_PIXEL_EXPORT_H

#include "pixel-buffer.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Encodes one native premultiplied pixel.
 * @param destination Destination bytes with capacity for the format.
 * @param pixel Native premultiplied 0xAARRGGBB pixel.
 * @param format Output layout.
 */
void StorePixel(std::uint8_t* destination, std::uint32_t pixel, PixelFormat format) noexcept;

}

#endif
