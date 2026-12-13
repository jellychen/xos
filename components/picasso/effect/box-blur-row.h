/**
 * @file box-blur-row.h
 * @brief Sliding integer box kernel shared by scalar and ISA implementations.
 */

#ifndef XOS_PICASSO_EFFECT_BOX_BLUR_ROW_H
#define XOS_PICASSO_EFFECT_BOX_BLUR_ROW_H

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Filters one padded row over a moving odd-width window.
 * @param source Padded input containing destination.size() + 2 * radius pixels.
 * @param destination Disjoint output for all complete windows.
 * @param radius Half width of the window, from 1 to 256.
 */
void BoxBlurRow(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination,
    int                            radius) noexcept;

#if defined(XOS_PICASSO_BLUR_NEON)
/**
 * @brief NEON moving-window box kernel with identical rounding to the scalar kernel.
 * @param source Padded input containing destination.size() + 2 * radius pixels.
 * @param destination Disjoint output for all complete windows.
 * @param radius Half width of the window, from 1 to 256.
 */
void BoxBlurRowNeon(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination,
    int                            radius) noexcept;
#endif

}

#endif
