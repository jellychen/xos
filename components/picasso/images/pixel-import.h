/**
 * @file pixel-import.h
 * @brief Converts interleaved straight RGBA bytes to native premultiplied pixels.
 */

#ifndef XOS_PICASSO_IMAGES_PIXEL_IMPORT_H
#define XOS_PICASSO_IMAGES_PIXEL_IMPORT_H

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Converts source RGBA into native 0xAARRGGBB words.
 * @param rgba Four straight RGBA bytes per destination pixel.
 * @param pixels Matching destination.
 */
void ImportRgba(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept;

/**
 * @brief Runs portable conversion for a complete span or final SIMD tail.
 * @param rgba Four straight RGBA bytes per destination pixel.
 * @param pixels Matching destination.
 */
void ImportRgbaScalar(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept;

}

#endif
