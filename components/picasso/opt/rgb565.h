/**
 * @file rgb565.h
 * @brief Contiguous row conversion between native RGB565 and premultiplied ARGB.
 */
#ifndef XOS_PICASSO_OPT_RGB565_H
#define XOS_PICASSO_OPT_RGB565_H

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Rounds premultiplied color channels onto a black-backed native RGB565 target.
 * @param source Input ARGB pixels.
 * @param bytes Output row with two bytes per pixel, potentially unaligned.
 */
void Export565(std::span<const std::uint32_t> source, std::span<std::uint8_t> bytes) noexcept;

/**
 * @brief Expands a native RGB565 row to opaque ARGB using nearest rounding.
 * @param bytes Input row containing two bytes per pixel.
 * @param target Output premultiplied pixels.
 */
void Import565(std::span<const std::uint8_t> bytes, std::span<std::uint32_t> target) noexcept;

}
#endif
