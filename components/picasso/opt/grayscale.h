/**
 * @file grayscale.h
 * @brief Contiguous premultiplied grayscale kernel.
 */

#ifndef XOS_PICASSO_OPT_GRAYSCALE_H
#define XOS_PICASSO_OPT_GRAYSCALE_H

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Converts RGB to fixed-point luminance while preserving alpha.
 * @param input Source pixels in premultiplied format.
 * @param output Equal-length destination, which may be the same range or be disjoint.
 */
void Grayscale(std::span<const std::uint32_t> input, std::span<std::uint32_t> output) noexcept;

}

#endif
