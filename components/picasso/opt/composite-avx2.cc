/**
 * @file composite-avx2.cc
 * @brief AVX2 solid-source ARGB compositing.
 */

#include "composite-opt.h"
#include "../images/pixel-import.h"

#if defined(XOS_PICASSO_CAN_AVX2)

#include <immintrin.h>

#include <bit>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Multiplies widened channel values by a normalized 8-bit inverse alpha.
 * @param channels Destination channels widened to 16-bit lanes.
 * @param factor Replicated inverse alpha.
 * @return Scaled channels rounded to nearest.
 */
__attribute__((target("avx2"))) __m256i ScaleChannels(__m256i channels, __m256i factor) noexcept {
    const __m256i product =
        _mm256_add_epi16(_mm256_mullo_epi16(channels, factor), _mm256_set1_epi16(128));
    return _mm256_srli_epi16(_mm256_add_epi16(product, _mm256_srli_epi16(product, 8)), 8);
}

/**
 * @brief Broadcasts the fourth lane of each widened RGBA/BGRA tuple.
 * @param lanes Two widened pixel tuples.
 * @return Alpha replicated within each pixel tuple.
 */
__attribute__((target("avx2"))) __m256i AlphaLanes(__m256i lanes) noexcept {
    constexpr int kFourth = _MM_SHUFFLE(3, 3, 3, 3);
    return _mm256_shufflehi_epi16(_mm256_shufflelo_epi16(lanes, kFourth), kFourth);
}

}

/**
 * @brief Processes groups of 8 pixels followed by a portable tail.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
__attribute__((target("avx2"))) void BlendAvx2(
    std::span<std::uint32_t> destination,
    std::uint32_t            color) noexcept {
    /*
     * Widen the destination bytes before multiplying. Packing restores byte order
     * within each 128-bit lane, including for unaligned subspans.
     */
    const __m256i source = _mm256_set1_epi32(std::bit_cast<std::int32_t>(color));
    const __m256i factor = _mm256_set1_epi16(static_cast<short>(255 - (color >> 24)));
    const __m256i zero   = _mm256_setzero_si256();
    std::size_t   index  = 0;
    for (; destination.size() - index >= 8; index += 8) {
        auto*         pixels = reinterpret_cast<__m256i*>(destination.data() + index);
        const __m256i packed = _mm256_loadu_si256(pixels);
        const __m256i low    = ScaleChannels(_mm256_unpacklo_epi8(packed, zero), factor);
        const __m256i high   = ScaleChannels(_mm256_unpackhi_epi8(packed, zero), factor);
        const __m256i scaled = _mm256_packus_epi16(low, high);
        _mm256_storeu_si256(pixels, _mm256_add_epi8(source, scaled));
    }
    BlendScalar(destination.subspan(index), color);
}

/**
 * @brief Multiplies destination channels by each source pixel's inverse alpha in parallel.
 * @param destination Matching premultiplied destination.
 * @param source Premultiplied input pixels.
 */
__attribute__((target("avx2"))) void BlendImageAvx2(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept {
    const auto  zero   = _mm256_setzero_si256();
    const auto  opaque = _mm256_set1_epi16(255);
    std::size_t index  = 0;
    for (; destination.size() - index >= 8; index += 8) {
        auto*      target = reinterpret_cast<__m256i*>(destination.data() + index);
        const auto over =
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(source.data() + index));
        const auto under = _mm256_loadu_si256(target);
        const auto factorLow =
            _mm256_sub_epi16(opaque, AlphaLanes(_mm256_unpacklo_epi8(over, zero)));
        const auto factorHigh =
            _mm256_sub_epi16(opaque, AlphaLanes(_mm256_unpackhi_epi8(over, zero)));
        const auto low  = ScaleChannels(_mm256_unpacklo_epi8(under, zero), factorLow);
        const auto high = ScaleChannels(_mm256_unpackhi_epi8(under, zero), factorHigh);
        _mm256_storeu_si256(target, _mm256_add_epi8(over, _mm256_packus_epi16(low, high)));
    }
    BlendImageScalar(destination.subspan(index), source.subspan(index));
}

/**
 * @brief Premultiplies eight straight RGBA pixels and swaps red and blue into native order.
 * @param rgba Four straight input bytes per pixel.
 * @param pixels Matching destination pixel span.
 */
__attribute__((target("avx2"))) void ImportRgbaAvx2(
    std::span<const std::uint8_t> rgba,
    std::span<std::uint32_t>      pixels) noexcept {
    const auto  zero  = _mm256_setzero_si256();
    const auto  red   = _mm256_set1_epi32(0x000000ff);
    const auto  blue  = _mm256_set1_epi32(0x00ff0000);
    const auto  green = _mm256_set1_epi32(0x0000ff00);
    const auto  alpha = _mm256_set1_epi32(std::bit_cast<std::int32_t>(0xff000000u));
    std::size_t index = 0;
    for (; pixels.size() - index >= 8; index += 8) {
        const auto input =
            _mm256_loadu_si256(reinterpret_cast<const __m256i*>(rgba.data() + index * 4));
        const auto lo     = _mm256_unpacklo_epi8(input, zero);
        const auto hi     = _mm256_unpackhi_epi8(input, zero);
        const auto scaled = _mm256_packus_epi16(
            ScaleChannels(lo, AlphaLanes(lo)), ScaleChannels(hi, AlphaLanes(hi)));
        const auto rb = _mm256_or_si256(
            _mm256_slli_epi32(_mm256_and_si256(scaled, red), 16),
            _mm256_srli_epi32(_mm256_and_si256(scaled, blue), 16));
        const auto ga =
            _mm256_or_si256(_mm256_and_si256(scaled, green), _mm256_and_si256(input, alpha));
        _mm256_storeu_si256(
            reinterpret_cast<__m256i*>(pixels.data() + index), _mm256_or_si256(rb, ga));
    }
    ImportRgbaScalar(rgba.subspan(index * 4), pixels.subspan(index));
}

}

#endif
