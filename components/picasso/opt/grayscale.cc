/**
 * @file grayscale.cc
 * @brief Portable, Arm NEON, SSE2 and WebAssembly grayscale kernels.
 */

#include "grayscale.h"

#include "composite-opt.h"

#include <bit>

#if defined(XOS_PICASSO_CAN_NEON)
#include <arm_neon.h>
#elif defined(XOS_PICASSO_CAN_SSE2)
#include <emmintrin.h>
#elif defined(XOS_PICASSO_CAN_WASM)
#include <wasm_simd128.h>
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Filters complete SIMD vectors, then uses the same rounding for remaining pixels.
 * @param input Native source pixels.
 * @param output Matching destination pixels.
 */
void Grayscale(std::span<const std::uint32_t> input, std::span<std::uint32_t> output) noexcept {
#if defined(XOS_PICASSO_CAN_NEON)
    /*
     * Split a sixteen-pixel block into byte planes, filter RGB, and write
     * the resulting gray with the untouched alpha in native byte order.
     */
    constexpr bool kLittle = std::endian::native == std::endian::little;
    constexpr int  kBlue   = kLittle ? 0 : 3;
    constexpr int  kGreen  = kLittle ? 1 : 2;
    constexpr int  kRed    = kLittle ? 2 : 1;
    constexpr int  kAlpha  = kLittle ? 3 : 0;
    while (input.size() >= 16) {
        const auto px    = vld4q_u8(reinterpret_cast<const std::uint8_t*>(input.data()));
        const auto red   = px.val[kRed];
        const auto green = px.val[kGreen];
        const auto blue  = px.val[kBlue];
        /**
         * @brief Computes the exact luminance ramps for eight RGB triples.
         * @param r Red channel bytes.
         * @param g Green channel bytes.
         * @param b Blue channel bytes.
         * @return Rounded luminance in one byte per pixel.
         */
        const auto weight = [](uint8x8_t r, uint8x8_t g, uint8x8_t b) {
            const auto rg = vmlal_u8(vmull_u8(r, vdup_n_u8(54)), g, vdup_n_u8(183));
            return vrshrn_n_u16(vmlal_u8(rg, b, vdup_n_u8(19)), 8);
        };
        const auto gray = vcombine_u8(
            weight(vget_low_u8(red), vget_low_u8(green), vget_low_u8(blue)),
            weight(vget_high_u8(red), vget_high_u8(green), vget_high_u8(blue)));
        uint8x16x4_t result{
            {gray, gray, gray, gray}
        };
        result.val[kAlpha] = px.val[kAlpha];
        vst4q_u8(reinterpret_cast<std::uint8_t*>(output.data()), result);
        input  = input.subspan(16);
        output = output.subspan(16);
    }
#elif defined(XOS_PICASSO_CAN_SSE2)
    /*
     * Each lane has a zero upper word, so packed 16-bit multiplication still
     * produces one luminance per native pixel without a deinterleave.
     */
    const auto byteMask  = _mm_set1_epi32(255);
    const auto alphaMask = _mm_set1_epi32(-16777216);
    while (input.size() >= 4) {
        const auto packed = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input.data()));
        const auto red    = _mm_and_si128(_mm_srli_epi32(packed, 16), byteMask);
        const auto green  = _mm_and_si128(_mm_srli_epi32(packed, 8), byteMask);
        const auto blue   = _mm_and_si128(packed, byteMask);
        const auto rg     = _mm_add_epi16(
            _mm_mullo_epi16(red, _mm_set1_epi16(54)), _mm_mullo_epi16(green, _mm_set1_epi16(183)));
        const auto sum  = _mm_add_epi16(rg, _mm_mullo_epi16(blue, _mm_set1_epi16(19)));
        const auto gray = _mm_srli_epi32(_mm_add_epi16(sum, _mm_set1_epi32(128)), 8);
        const auto rgb =
            _mm_or_si128(gray, _mm_or_si128(_mm_slli_epi32(gray, 8), _mm_slli_epi32(gray, 16)));
        _mm_storeu_si128(
            reinterpret_cast<__m128i*>(output.data()),
            _mm_or_si128(_mm_and_si128(packed, alphaMask), rgb));
        input  = input.subspan(4);
        output = output.subspan(4);
    }
#elif defined(XOS_PICASSO_CAN_WASM)
    /*
     * WebAssembly supports multiplication directly in each native pixel lane.
     */
    const auto byteMask  = wasm_i32x4_splat(255);
    const auto alphaMask = wasm_i32x4_splat(-16777216);
    while (input.size() >= 4) {
        const auto packed = wasm_v128_load(input.data());
        const auto red    = wasm_v128_and(wasm_u32x4_shr(packed, 16), byteMask);
        const auto green  = wasm_v128_and(wasm_u32x4_shr(packed, 8), byteMask);
        const auto blue   = wasm_v128_and(packed, byteMask);
        const auto rg     = wasm_i32x4_add(
            wasm_i32x4_mul(red, wasm_i32x4_splat(54)),
            wasm_i32x4_mul(green, wasm_i32x4_splat(183)));
        const auto sum  = wasm_i32x4_add(rg, wasm_i32x4_mul(blue, wasm_i32x4_splat(19)));
        const auto gray = wasm_u32x4_shr(wasm_i32x4_add(sum, wasm_i32x4_splat(128)), 8);
        const auto rgb  = wasm_i32x4_mul(gray, wasm_i32x4_splat(0x010101));
        wasm_v128_store(output.data(), wasm_v128_or(wasm_v128_and(packed, alphaMask), rgb));
        input  = input.subspan(4);
        output = output.subspan(4);
    }
#endif
    for (std::size_t x = 0; x < input.size(); ++x) {
        const auto pixel = input[x];
        const auto gray =
            (54 * ((pixel >> 16) & 255) + 183 * ((pixel >> 8) & 255) + 19 * (pixel & 255) + 128) >>
            8;
        output[x] = (pixel & 0xff000000) | (gray * 0x010101);
    }
}

}
