/**
 * @file composite-sse2.cc
 * @brief SSE2 solid-source ARGB compositing.
 */

#include "composite-opt.h"
#include "../images/pixel-import.h"

#if defined(XOS_PICASSO_CAN_SSE2)

#include <emmintrin.h>

#include <bit>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Multiplies widened channel values by a normalized 8-bit inverse alpha.
 * @param channels Destination channels widened to 16-bit lanes.
 * @param factor Replicated inverse alpha.
 * @return Scaled channels rounded to nearest.
 */
__m128i ScaleChannels(__m128i channels, __m128i factor) noexcept {
    const __m128i product = _mm_add_epi16(_mm_mullo_epi16(channels, factor), _mm_set1_epi16(128));
    return _mm_srli_epi16(_mm_add_epi16(product, _mm_srli_epi16(product, 8)), 8);
}

/**
 * @brief Broadcasts the fourth lane of each widened RGBA/BGRA tuple.
 * @param lanes Two widened pixel tuples.
 * @return Alpha replicated within each pixel tuple.
 */
__m128i AlphaLanes(__m128i lanes) noexcept {
    constexpr int kFourth = _MM_SHUFFLE(3, 3, 3, 3);
    return _mm_shufflehi_epi16(_mm_shufflelo_epi16(lanes, kFourth), kFourth);
}

}

/**
 * @brief Processes groups of 4 pixels followed by a portable tail.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendSse2(std::span<std::uint32_t> destination, std::uint32_t color) noexcept {
    /*
     * Widen the destination bytes before multiplying. Packing restores byte order
     * within each 128-bit lane, including for unaligned subspans.
     */
    const __m128i source = _mm_set1_epi32(std::bit_cast<std::int32_t>(color));
    const __m128i factor = _mm_set1_epi16(static_cast<short>(255 - (color >> 24)));
    const __m128i zero   = _mm_setzero_si128();
    std::size_t   index  = 0;
    for (; destination.size() - index >= 4; index += 4) {
        auto*         pixels = reinterpret_cast<__m128i*>(destination.data() + index);
        const __m128i packed = _mm_loadu_si128(pixels);
        const __m128i low    = ScaleChannels(_mm_unpacklo_epi8(packed, zero), factor);
        const __m128i high   = ScaleChannels(_mm_unpackhi_epi8(packed, zero), factor);
        const __m128i scaled = _mm_packus_epi16(low, high);
        _mm_storeu_si128(pixels, _mm_add_epi8(source, scaled));
    }
    BlendScalar(destination.subspan(index), color);
}

/**
 * @brief Multiplies destination channels by each source pixel's inverse alpha in parallel.
 * @param destination Matching premultiplied destination.
 * @param source Premultiplied input pixels.
 */
void BlendImageSse2(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept {
    const auto  zero   = _mm_setzero_si128();
    const auto  opaque = _mm_set1_epi16(255);
    std::size_t index  = 0;
    for (; destination.size() - index >= 4; index += 4) {
        auto*      target = reinterpret_cast<__m128i*>(destination.data() + index);
        const auto over  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source.data() + index));
        const auto under = _mm_loadu_si128(target);
        const auto factorLow  = _mm_sub_epi16(opaque, AlphaLanes(_mm_unpacklo_epi8(over, zero)));
        const auto factorHigh = _mm_sub_epi16(opaque, AlphaLanes(_mm_unpackhi_epi8(over, zero)));
        const auto low        = ScaleChannels(_mm_unpacklo_epi8(under, zero), factorLow);
        const auto high       = ScaleChannels(_mm_unpackhi_epi8(under, zero), factorHigh);
        _mm_storeu_si128(target, _mm_add_epi8(over, _mm_packus_epi16(low, high)));
    }
    BlendImageScalar(destination.subspan(index), source.subspan(index));
}

/**
 * @brief Premultiplies four straight RGBA pixels and swaps red and blue into native order.
 * @param rgba Four straight input bytes per pixel.
 * @param pixels Matching destination pixel span.
 */
void ImportRgbaSse2(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept {
    const auto  zero  = _mm_setzero_si128();
    const auto  red   = _mm_set1_epi32(0x000000ff);
    const auto  blue  = _mm_set1_epi32(0x00ff0000);
    const auto  green = _mm_set1_epi32(0x0000ff00);
    const auto  alpha = _mm_set1_epi32(std::bit_cast<std::int32_t>(0xff000000u));
    std::size_t index = 0;
    for (; pixels.size() - index >= 4; index += 4) {
        const auto input =
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(rgba.data() + index * 4));
        const auto lo = _mm_unpacklo_epi8(input, zero);
        const auto hi = _mm_unpackhi_epi8(input, zero);
        const auto scaled =
            _mm_packus_epi16(ScaleChannels(lo, AlphaLanes(lo)), ScaleChannels(hi, AlphaLanes(hi)));
        const auto rb = _mm_or_si128(
            _mm_slli_epi32(_mm_and_si128(scaled, red), 16),
            _mm_srli_epi32(_mm_and_si128(scaled, blue), 16));
        const auto ga = _mm_or_si128(_mm_and_si128(scaled, green), _mm_and_si128(input, alpha));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(pixels.data() + index), _mm_or_si128(rb, ga));
    }
    ImportRgbaScalar(rgba.subspan(index * 4), pixels.subspan(index));
}

}

#endif
