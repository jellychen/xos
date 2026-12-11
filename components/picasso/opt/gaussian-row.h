/**
 * @file gaussian-row.h
 * @brief Direct Gaussian convolution and optional exact-rounding acceleration.
 */

#ifndef XOS_PICASSO_OPT_GAUSSIAN_ROW_H
#define XOS_PICASSO_OPT_GAUSSIAN_ROW_H

#include <cstdint>
#include <span>

#if defined(XOS_PICASSO_BLUR_NEON) && defined(__aarch64__) && defined(__ARM_NEON)
#define XOS_PICASSO_EXACT_BLUR_NEON
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Evaluates a padded Gaussian window in double precision.
 * @param input Pixels under the kernel.
 * @param weights Matching normalized double-precision weights.
 * @return The nearest premultiplied channel values.
 */
[[nodiscard]] inline std::uint32_t GaussianPixel(
    std::span<const std::uint32_t> input,
    std::span<const double>        weights) noexcept {
    /*
     * Each channel has its own ordered sum. Preserve that order for
     * samples whose fixed-point rounding cannot be certified.
     */
    double blue  = 0.0;
    double green = 0.0;
    double red   = 0.0;
    double alpha = 0.0;
    for (std::size_t tap = 0; tap < weights.size(); ++tap) {
        const auto   pixel  = input[tap];
        const double weight = weights[tap];
        blue += (pixel & 255) * weight;
        green += ((pixel >> 8) & 255) * weight;
        red += ((pixel >> 16) & 255) * weight;
        alpha += (pixel >> 24) * weight;
    }
    return static_cast<std::uint32_t>(blue + 0.5) | (static_cast<std::uint32_t>(green + 0.5) << 8) |
           (static_cast<std::uint32_t>(red + 0.5) << 16) |
           (static_cast<std::uint32_t>(alpha + 0.5) << 24);
}

#if defined(XOS_PICASSO_EXACT_BLUR_NEON)
/**
 * @brief Convolves a padded row and resolves uncertain results using the double kernel.
 * @param input Padded input with a full window for every output.
 * @param output Destination pixels.
 * @param weights Double-precision symmetric weights.
 * @param fixed Symmetric coefficients on a 16-bit fractional scale.
 * @param error Upper bound on the channel error in fixed-point units.
 */
void GaussianRowNeon(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::span<const double>        weights,
    std::span<const std::uint16_t> fixed,
    unsigned                       error) noexcept;
#endif

}

#endif
