/**
 * @file gaussian-row-neon.cc
 * @brief Arm NEON Gaussian convolution with double-precision rounding checks.
 */

#include "gaussian-row.h"

#if defined(XOS_PICASSO_EXACT_BLUR_NEON)

#include <arm_neon.h>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Checks whether the per-channel error interval can cross a rounding threshold.
 * @param sums Fixed-point channel accumulators.
 * @param error Maximum absolute error in coefficient units.
 * @return Whether at least one channel requires double-precision evaluation.
 */
bool NeedsDouble(uint32x4_t sums, uint32x4_t error) noexcept {
    const auto fraction = vandq_u32(sums, vdupq_n_u32(0xffff));
    const auto distance = vabdq_u32(fraction, vdupq_n_u32(0x8000));
    return vminvq_u32(distance) <= vgetq_lane_u32(error, 0);
}

}

/**
 * @brief Accumulates both sides of the symmetric kernel for two pixels at once.
 * @param input Padded input.
 * @param output Destination row.
 * @param weights Normalized double weights for uncertain results.
 * @param fixed Quantized weights.
 * @param error Worst-case fixed-point rounding error.
 */
void GaussianRowNeon(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::span<const double>        weights,
    std::span<const std::uint16_t> fixed,
    unsigned                       error) noexcept {
    const auto  radius = fixed.size() / 2;
    std::size_t x      = 0;
    for (; output.size() - x >= 2; x += 2) {
        const auto* window = input.data() + x;
        const auto  center = vmovl_u8(vreinterpret_u8_u32(vld1_u32(window + radius)));
        auto        first  = vmull_n_u16(vget_low_u16(center), fixed[radius]);
        auto        second = vmull_high_n_u16(center, fixed[radius]);
        for (std::size_t tap = 0; tap < radius; ++tap) {
            /*
             * The two taps share a weight. The byte pairs sum to at most 510,
             * and each full channel accumulator stays below 2^25.
             */
            const auto left  = vreinterpret_u8_u32(vld1_u32(window + tap));
            const auto right = vreinterpret_u8_u32(vld1_u32(window + 2 * radius - tap));
            const auto pair  = vaddl_u8(left, right);
            first            = vmlal_n_u16(first, vget_low_u16(pair), fixed[tap]);
            second           = vmlal_high_n_u16(second, pair, fixed[tap]);
        }

        /*
         * Pack both predicted pixels. Re-evaluate only a channel group that
         * lies close enough to a rounding boundary for the prediction to differ.
         */
        const auto rounded = vrshrn_high_n_u32(vrshrn_n_u32(first, 16), second, 16);
        vst1_u32(output.data() + x, vreinterpret_u32_u8(vmovn_u16(rounded)));
        const auto bound = vdupq_n_u32(error);
        if (NeedsDouble(first, bound)) {
            output[x] = GaussianPixel(input.subspan(x, weights.size()), weights);
        }
        if (NeedsDouble(second, bound)) {
            output[x + 1] = GaussianPixel(input.subspan(x + 1, weights.size()), weights);
        }
    }
    if (x < output.size()) {
        output[x] = GaussianPixel(input.subspan(x, weights.size()), weights);
    }
}

}

#endif
