/**
 * @file box-blur-neon.cc
 * @brief Arm NEON moving-window blur for packed premultiplied pixels.
 */

#include "../effect/box-blur-row.h"

#if defined(XOS_PICASSO_BLUR_NEON) && (defined(__ARM_NEON) || defined(__ARM_NEON__))

#include <arm_neon.h>

#include <algorithm>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Expands the four native-order byte channels of one pixel for accumulation.
 * @param pixel Packed ARGB pixel.
 * @return Four independent unsigned 32-bit channel lanes.
 */
uint32x4_t Unpack(std::uint32_t pixel) noexcept {
    return vmovl_u16(vget_low_u16(vmovl_u8(vcreate_u8(pixel))));
}

/**
 * @brief Packs four channel lanes that already fit in eight bits.
 * @param lanes Normalized output channel lanes.
 * @return Packed ARGB pixel.
 */
std::uint32_t Pack(uint32x4_t lanes) noexcept {
    const auto narrowed = vmovn_u16(vcombine_u16(vmovn_u32(lanes), vdup_n_u16(0)));
    return vget_lane_u32(vreinterpret_u32_u8(narrowed), 0);
}

}

/**
 * @brief Updates four sliding sums in parallel, using corrected fixed-point division.
 * @param source Padded source row.
 * @param destination Matching output row.
 * @param radius Half width of the moving average.
 */
void BoxBlurRowNeon(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination,
    int                            radius) noexcept {
    const auto              r             = static_cast<std::size_t>(radius);
    const auto              divisor       = static_cast<std::uint32_t>(2 * radius + 1);
    constexpr std::uint32_t kScale        = 1u << 24;
    const auto              multiplier    = vdupq_n_u32((kScale + divisor - 1) / divisor);
    const auto              divisorVector = vdupq_n_u32(divisor);
    const auto              round         = vdupq_n_u32(static_cast<std::uint32_t>(radius));
    auto                    sum           = vdupq_n_u32(0);

    /*
     * A 24-bit reciprocal can overestimate by at most one. Use the exact
     * quotient inequality to correct that case and preserve scalar rounding.
     */
    for (std::size_t index = 0; index < std::min(r + 1, source.size()); ++index) {
        sum = vaddq_u32(sum, Unpack(source[index]));
    }
    for (std::size_t index = 0; index < source.size(); ++index) {
        const auto rounded  = vaddq_u32(sum, round);
        const auto estimate = vshrq_n_u32(vmulq_u32(rounded, multiplier), 24);
        const auto tooHigh  = vcgtq_u32(vmulq_u32(estimate, divisorVector), rounded);
        destination[index]  = Pack(vaddq_u32(estimate, tooHigh));
        if (index >= r) {
            sum = vsubq_u32(sum, Unpack(source[index - r]));
        }
        if (index + r + 1 < source.size()) {
            sum = vaddq_u32(sum, Unpack(source[index + r + 1]));
        }
    }
}

/**
 * @brief Routes box blur to its NEON implementation on a NEON-baseline target.
 * @param source Padded source row.
 * @param destination Matching output row.
 * @param radius Half width of the moving average.
 */
void BoxBlurRow(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination,
    int                            radius) noexcept {
    BoxBlurRowNeon(source, destination, radius);
}

}

#endif
