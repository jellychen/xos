/**
 * @file box-blur-neon.cc
 * @brief Arm NEON moving-window blur for packed premultiplied pixels.
 */

#include "../effect/box-blur-row.h"

#if defined(XOS_PICASSO_BLUR_NEON) && (defined(__ARM_NEON) || defined(__ARM_NEON__))

#include <arm_neon.h>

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
 * @brief Updates four sliding sums in parallel, rounding to the nearest byte.
 * @param source Padded source row.
 * @param destination Disjoint output for complete windows.
 * @param radius Half width of the moving average.
 */
void BoxBlurRowNeon(
    std::span<const std::uint32_t> source,
    std::span<std::uint32_t>       destination,
    int                            radius) noexcept {
    /*
     * The odd divisor is at most 513. The closest possible average to
     * a half-integer is at least 1/1026 away. Conversion is exact up to
     * 513 * 255 and single-precision reciprocal and multiply errors stay
     * below 0.0001, so rounding agrees with integer division.
     */
    const auto  taps  = static_cast<std::size_t>(2 * radius + 1);
    const float scale = 1.0f / static_cast<float>(taps);
    auto        sum   = vdupq_n_u32(0);
    for (std::size_t index = 0; index + 1 < taps; ++index) {
        sum = vaddq_u32(sum, Unpack(source[index]));
    }

    /*
     * Each iteration consumes one incoming pixel and retires one outgoing pixel.
     */
    for (std::size_t index = 0; index < destination.size(); ++index) {
        sum                = vaddq_u32(sum, Unpack(source[index + taps - 1]));
        const auto average = vmulq_n_f32(vcvtq_f32_u32(sum), scale);
#if defined(__aarch64__)
        destination[index] = Pack(vcvtaq_u32_f32(average));
#else
        destination[index] = Pack(vcvtq_u32_f32(vaddq_f32(average, vdupq_n_f32(0.5f))));
#endif
        sum = vsubq_u32(sum, Unpack(source[index]));
    }
}

/**
 * @brief Routes box blur to its NEON implementation on a NEON-baseline target.
 * @param source Padded source row.
 * @param destination Disjoint output for complete windows.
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
