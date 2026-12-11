/**
 * @file saturation.h
 * @brief Exact fixed-point RGB saturation of premultiplied pixels.
 */
#ifndef XOS_PICASSO_OPT_SATURATION_H
#define XOS_PICASSO_OPT_SATURATION_H

#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Interpolates each RGB component away from fixed-point luminance.
 * @param input Premultiplied ARGB pixels.
 * @param output Equally sized, identical or disjoint destination.
 * @param factor Saturation in units of 1/256 in the inclusive range [0,4096].
 */
void AdjustSaturation(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    int                            factor) noexcept;

}
#endif
