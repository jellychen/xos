/**
 * @file composite-neon.cc
 * @brief Arm NEON solid-source ARGB compositing.
 */

#include "composite-opt.h"
#include "../images/pixel-import.h"

#if defined(XOS_PICASSO_CAN_NEON)

#include <arm_neon.h>

#include <bit>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Multiplies eight channels by a normalized 8-bit inverse alpha.
 * @param channels Source values to attenuate.
 * @param factor Replicated inverse alpha.
 * @return Channels rounded to nearest.
 */
uint8x8_t ScaleChannels(uint8x8_t channels, uint8x8_t factor) noexcept {
    const uint16x8_t product = vmull_u8(channels, factor);
    return vraddhn_u16(product, vrshrq_n_u16(product, 8));
}

/**
 * @brief Uses one shift for the two inverse alphas that round exactly as division by two.
 * @tparam RoundUp Whether to round an odd destination channel up.
 * @param destination Writable premultiplied words.
 * @param source Premultiplied ARGB replicated across all lanes.
 * @return Number of pixels handled by SIMD.
 */
template <bool RoundUp>
std::size_t BlendHalf(std::span<std::uint32_t> destination, uint8x16_t source) noexcept {
    std::size_t x = 0;
    for (; destination.size() - x >= 4; x += 4) {
        auto*      pixels = destination.data() + x;
        const auto values = vreinterpretq_u8_u32(vld1q_u32(pixels));
        const auto scaled = RoundUp ? vrshrq_n_u8(values, 1) : vshrq_n_u8(values, 1);
        vst1q_u32(pixels, vreinterpretq_u32_u8(vaddq_u8(source, scaled)));
    }
    return x;
}

#if defined(__aarch64__)
/**
 * @brief Scales all sixteen channel bytes without splitting the loaded vector.
 * @param channels Destination channels.
 * @param factor Matching replicated inverse alpha for each pixel.
 * @return Destination channels scaled with exact byte rounding.
 */
uint8x16_t ScalePacked(uint8x16_t channels, uint8x16_t factor) noexcept {
    const auto low  = vmull_u8(vget_low_u8(channels), vget_low_u8(factor));
    const auto high = vmull_high_u8(channels, factor);
    return vraddhn_high_u16(vraddhn_u16(low, vrshrq_n_u16(low, 8)), high, vrshrq_n_u16(high, 8));
}
#endif

}

/**
 * @brief Processes groups of four pixels followed by a portable tail.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendNeon(std::span<std::uint32_t> destination, std::uint32_t color) noexcept {
    /*
     * Broadcast native-endian words so channel positions match the image storage.
     */
    const uint8x8_t  factor = vdup_n_u8(static_cast<std::uint8_t>(255 - (color >> 24)));
    const uint8x16_t source = vreinterpretq_u8_u32(vdupq_n_u32(color));
    /*
     * round(d * 127 / 255) is floor(d / 2), and the neighboring
     * coefficient 128 / 255 rounds odd channels up.
     */
    const unsigned alpha = color >> 24;
    if (alpha == 128 || alpha == 127) {
        const auto count = alpha == 128 ? BlendHalf<false>(destination, source)
                                        : BlendHalf<true>(destination, source);
        BlendScalar(destination.subspan(count), color);
        return;
    }

    std::size_t index = 0;
    for (; destination.size() - index >= 4; index += 4) {
        auto*            pixels = destination.data() + index;
        const uint8x16_t values = vreinterpretq_u8_u32(vld1q_u32(pixels));
        const uint8x16_t scaled = vcombine_u8(
            ScaleChannels(vget_low_u8(values), factor),
            ScaleChannels(vget_high_u8(values), factor));
        vst1q_u32(pixels, vreinterpretq_u32_u8(vaddq_u8(source, scaled)));
    }
    BlendScalar(destination.subspan(index), color);
}

/**
 * @brief Composites packed varying sources in SIMD blocks, followed by a portable tail.
 * @param destination Matching premultiplied destination.
 * @param source Premultiplied input pixels.
 */
void BlendImageNeon(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept {
    constexpr int kAlpha = std::endian::native == std::endian::little ? 3 : 0;
    std::size_t   index  = 0;
#if defined(__aarch64__)
    /*
     * Extract alpha in one byte shuffle and keep memory operations packed.
     */
    const std::uint8_t indices[]{
        kAlpha,
        kAlpha,
        kAlpha,
        kAlpha,
        kAlpha + 4,
        kAlpha + 4,
        kAlpha + 4,
        kAlpha + 4,
        kAlpha + 8,
        kAlpha + 8,
        kAlpha + 8,
        kAlpha + 8,
        kAlpha + 12,
        kAlpha + 12,
        kAlpha + 12,
        kAlpha + 12};
    const auto lookup = vld1q_u8(indices);
    /**
     * @brief Composites four premultiplied words without any alignment assumption.
     * @param offset Offset from the beginning of both rows.
     */
    const auto four = [&](std::size_t offset) {
        auto*      out     = destination.data() + offset;
        const auto over    = vreinterpretq_u8_u32(vld1q_u32(source.data() + offset));
        const auto under   = vreinterpretq_u8_u32(vld1q_u32(out));
        const auto inverse = vmvnq_u8(vqtbl1q_u8(over, lookup));
        vst1q_u32(out, vreinterpretq_u32_u8(vaddq_u8(over, ScalePacked(under, inverse))));
    };
    for (; destination.size() - index >= 16; index += 16) {
        four(index);
        four(index + 4);
        four(index + 8);
        four(index + 12);
    }
    for (; destination.size() - index >= 4; index += 4) {
        four(index);
    }
#else
    for (; destination.size() - index >= 8; index += 8) {
        auto*       target  = reinterpret_cast<std::uint8_t*>(destination.data() + index);
        const auto* input   = reinterpret_cast<const std::uint8_t*>(source.data() + index);
        const auto  over    = vld4_u8(input);
        auto        under   = vld4_u8(target);
        const auto  inverse = vmvn_u8(over.val[kAlpha]);
        for (int channel = 0; channel < 4; ++channel) {
            under.val[channel] =
                vadd_u8(over.val[channel], ScaleChannels(under.val[channel], inverse));
        }
        vst4_u8(target, under);
    }
#endif
    BlendImageScalar(destination.subspan(index), source.subspan(index));
}

/**
 * @brief Deinterleaves eight RGBA pixels, multiplies RGB and stores in native byte order.
 * @param rgba Four straight input bytes per pixel.
 * @param pixels Matching destination pixel span.
 */
void ImportRgbaNeon(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept {
    std::size_t index = 0;
    for (; pixels.size() - index >= 8; index += 8) {
        const auto straight = vld4_u8(rgba.data() + index * 4);
        const auto alpha    = straight.val[3];
        const auto red      = ScaleChannels(straight.val[0], alpha);
        const auto green    = ScaleChannels(straight.val[1], alpha);
        const auto blue     = ScaleChannels(straight.val[2], alpha);
        const uint8x8x4_t premultiplied = std::endian::native == std::endian::little ?
            uint8x8x4_t{{blue, green, red, alpha}} : uint8x8x4_t{{alpha, red, green, blue}};
        vst4_u8(reinterpret_cast<std::uint8_t*>(pixels.data() + index), premultiplied);
    }
    ImportRgbaScalar(rgba.subspan(index * 4), pixels.subspan(index));
}

}

#endif
