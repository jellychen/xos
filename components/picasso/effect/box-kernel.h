/**
 * @file box-kernel.h
 * @brief Shared Gaussian weights and integer windows for CPU and device filters.
 */

#ifndef XOS_PICASSO_EFFECT_BOX_KERNEL_H
#define XOS_PICASSO_EFFECT_BOX_KERNEL_H

#include "blur-axis.h"

#include <array>
#include <optional>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Describes separable filters using moving averages or discrete Gaussian weights.
 * @details A direct axis records its full support in the first radius and zeroes the others.
 */
struct BoxKernel {
    /**
     * @brief Computes odd windows by matching the requested variance.
     * @param sigma Standard deviation in pixels, zero or at least two.
     * @return Three half widths, all zero for a disabled axis.
     */
    [[nodiscard]] static std::array<int, 3> Radii(double sigma) noexcept;

    /**
     * @brief Form the same discrete Gaussian weights for both rendering backends.
     * @param sigma Positive standard deviation in pixels.
     * @param weights Output in increasing offset order, resized to the complete window.
     * @throws std::bad_alloc When storage cannot be obtained.
     */
    static void MakeWeights(double sigma, std::vector<double>& weights);

    /**
     * @brief Selects a bounded kernel that fits in a device tile.
     * @param blur Borrowed filter or null when no filtering was requested.
     * @param limit Direct tap radius. Three box passes allow half as much again.
     * @return Empty for absent, identity or oversized filters.
     */
    [[nodiscard]] static std::optional<BoxKernel> ForBlur(
        const GaussianBlur* blur,
        int                 limit) noexcept;

    /**
     * @brief Horizontal radii in execution order, in pixels.
     */
    std::array<int, 3> horizontal_;

    /**
     * @brief Vertical radii in execution order, in pixels.
     */
    std::array<int, 3> vertical_;

    /**
     * @brief Extend edge pixels instead of padding the input with transparent black.
     */
    bool clamp_;

    /**
     * @brief Direct Gaussian or combined box weights per axis. Empty for sliding scans.
     */
    std::array<BlurAxis, 2> direct_{};
};

}

#endif
