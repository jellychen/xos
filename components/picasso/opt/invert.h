/**
 * @file invert.h
 * @brief Contiguous premultiplied inversion kernel.
 */

#ifndef XOS_PICASSO_OPT_INVERT_H
#define XOS_PICASSO_OPT_INVERT_H

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Subtracts premultiplied color channels from alpha, retaining the alpha byte.
 * @param input Source pixels in premultiplied format.
 * @param output Equal-length destination, which may be the same range or be disjoint.
 */
void InvertPixels(std::span<const std::uint32_t> input, std::span<std::uint32_t> output) noexcept;

}

#endif
