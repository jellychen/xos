/**
 * @file blur-axis.h
 * @brief Symmetric single-pass kernels for short box cascades and exact Gaussian blurs.
 */

#ifndef XOS_PICASSO_EFFECT_BLUR_AXIS_H
#define XOS_PICASSO_EFFECT_BLUR_AXIS_H

#include "gaussian-blur.h"

#include <array>
#include <cmath>
#include <numbers>

namespace XOS::Picasso::Detail {

/**
 * @brief Describes one direct convolution. Zeroes select an inactive axis or a sliding scan.
 * @details A short cascade stores the base window width instead of a Gaussian deviation.
 */
struct BlurAxis {
    /**
     * @brief Selects a Gaussian, a combined box kernel or the existing wide scan.
     * @param sigma Nonnegative deviation along this axis, in pixels.
     * @param quality Exact convolution or the fast approximation.
     * @return Direct filter key, empty for a wide scan or a disabled axis.
     */
    [[nodiscard]] static BlurAxis Resolve(double sigma, BlurQuality quality) noexcept {
        if (quality == BlurQuality::EXACT || sigma < 2) {
            return {sigma, 0};
        }

        /*
         * The SVG three-box approximation uses two equal windows. An even
         * width shifts their centers in opposite directions and widens the
         * last window by one. Width six is the largest with a 16-bit sum.
         */
        constexpr double kFactor = 0.75 * std::numbers::sqrt2 / std::numbers::inv_sqrtpi;
        const unsigned   width   = static_cast<unsigned>(sigma * kFactor + 0.5);
        return {0, width <= 6 ? width : 0};
    }

    /**
     * @brief Test whether this axis has a finite table of direct coefficients.
     * @return True for a Gaussian or a short combined kernel.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return sigma_ != 0 || window_ != 0;
    }

    /**
     * @brief Compare the complete coefficient key, including the approximation type.
     * @param other Key from another draw or retained filter.
     * @return True when the coefficient table can be reused.
     */
    [[nodiscard]] bool operator==(const BlurAxis& other) const noexcept = default;

    /**
     * @brief Compute the symmetric halo needed by a direct pass.
     * @return Radius in source pixels or zero for an empty key.
     */
    [[nodiscard]] constexpr unsigned Radius() const noexcept {
        return window_ ? (3 * window_ - 2) / 2 : static_cast<unsigned>(std::ceil(3 * sigma_));
    }

    /**
     * @brief Count equiprobable offsets before normalizing the combined kernel.
     * @return Divisor in the range 80 through 252 for a short cascade, zero otherwise.
     */
    [[nodiscard]] constexpr unsigned Divisor() const noexcept {
        return window_ * window_ * (window_ | 1u);
    }

    /**
     * @brief Convolve the triangular sum of the first two windows with the final box.
     * @return Integer multiplicities in order from the center to the positive halo.
     * @pre The selected base window is four, five or six.
     */
    [[nodiscard]] constexpr std::array<unsigned, 9> Counts() const noexcept {
        std::array<unsigned, 9> counts{};
        /*
         * At signed distance d, the first pair overlaps in window - |d|
         * positions. Symmetry lets each coefficient serve both sides.
         */
        const int width = static_cast<int>(window_), half = width / 2;
        for (int i = 0; i <= static_cast<int>(Radius()); ++i) {
            for (int j = i - half; j <= i + half; ++j) {
                const int distance = j < 0 ? -j : j;
                if (distance < width) {
                    counts[i] += width - distance;
                }
            }
        }
        return counts;
    }

    /**
     * @brief Standard deviation in pixels for a direct Gaussian, zero otherwise.
     */
    double sigma_ = 0;

    /**
     * @brief Base box width in pixels for a combined cascade, zero otherwise.
     */
    unsigned window_ = 0;
};

}

#endif
