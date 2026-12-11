/**
 * @file saturation.cc
 * @brief Saturation adjustment using a shared luminance term and one final rounding.
 */

#include "saturation.h"
#include "composite-opt.h"

#include <algorithm>

#if defined(XOS_PICASSO_CAN_NEON)
#include <arm_neon.h>
#elif defined(XOS_PICASSO_CAN_SSE2)
#include <emmintrin.h>
#elif defined(XOS_PICASSO_CAN_WASM)
#include <wasm_simd128.h>
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Computes luminance and saturation directly in premultiplied byte units.
 * @param input Source ARGB pixels.
 * @param output Equal-sized destination.
 * @param factor Q8 saturation in [0,4096].
 */
void AdjustSaturation(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    int                            factor) noexcept {
    std::size_t i = 0;
#if defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2) || defined(XOS_PICASSO_CAN_WASM)
    for (; i + 4 <= input.size(); i += 4) {
#if defined(XOS_PICASSO_CAN_NEON)
        const auto p    = vreinterpretq_s32_u32(vld1q_u32(input.data() + i));
        const auto mask = vdupq_n_s32(255);
        const auto r    = vandq_s32(vshrq_n_s32(p, 16), mask);
        const auto g    = vandq_s32(vshrq_n_s32(p, 8), mask);
        const auto b    = vandq_s32(p, mask);
        const auto a    = vandq_s32(vshrq_n_s32(p, 24), mask);
        const auto lum  = vmlaq_n_s32(vmlaq_n_s32(vmulq_n_s32(r, 54), g, 183), b, 19);
        const auto base = vmlaq_n_s32(vdupq_n_s32(32768), lum, 256 - factor);

        /**
         * @brief Rounds and clamps four components to their corresponding alpha bytes.
         */
        const auto channel = [&](int32x4_t c) {
            return vmaxq_s32(
                vdupq_n_s32(0), vminq_s32(a, vshrq_n_s32(vmlaq_n_s32(base, c, factor * 256), 16)));
        };
        const auto rg     = vorrq_s32(vshlq_n_s32(channel(r), 16), vshlq_n_s32(channel(g), 8));
        const auto result = vorrq_s32(vorrq_s32(vshlq_n_s32(a, 24), rg), channel(b));
        vst1q_u32(output.data() + i, vreinterpretq_u32_s32(result));
#elif defined(XOS_PICASSO_CAN_SSE2)
        const auto p    = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input.data() + i));
        const auto mask = _mm_set1_epi32(255);
        const auto r    = _mm_and_si128(_mm_srli_epi32(p, 16), mask);
        const auto g    = _mm_and_si128(_mm_srli_epi32(p, 8), mask);
        const auto b    = _mm_and_si128(p, mask);
        const auto a    = _mm_srli_epi32(p, 24);

        /**
         * @brief Multiplies one signed low halfword in each lane into a full-width product.
         */
        const auto product = [](__m128i c, int k) {
            return _mm_madd_epi16(c, _mm_set1_epi32(static_cast<std::uint16_t>(k)));
        };
        const auto lum =
            _mm_add_epi32(_mm_add_epi32(product(r, 54), product(g, 183)), product(b, 19));
        const auto base = _mm_add_epi32(
            product(_mm_sub_epi32(lum, _mm_set1_epi32(32768)), 256 - factor),
            _mm_set1_epi32(32768 * (257 - factor)));

        /**
         * @brief Rounds and clamps four signed results without SSE4.1 min/max instructions.
         */
        const auto channel = [&](__m128i c) {
            const auto rounded =
                _mm_srai_epi32(_mm_add_epi32(base, _mm_slli_epi32(product(c, factor), 8)), 16);
            const auto positive = _mm_andnot_si128(_mm_srai_epi32(rounded, 31), rounded);
            const auto high     = _mm_cmpgt_epi32(positive, a);
            return _mm_or_si128(_mm_and_si128(high, a), _mm_andnot_si128(high, positive));
        };
        const auto rg = _mm_or_si128(_mm_slli_epi32(channel(r), 16), _mm_slli_epi32(channel(g), 8));
        const auto result = _mm_or_si128(_mm_or_si128(_mm_slli_epi32(a, 24), rg), channel(b));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output.data() + i), result);
#else
        const auto p    = wasm_v128_load(input.data() + i);
        const auto mask = wasm_i32x4_splat(255);
        const auto r    = wasm_v128_and(wasm_u32x4_shr(p, 16), mask);
        const auto g    = wasm_v128_and(wasm_u32x4_shr(p, 8), mask);
        const auto b    = wasm_v128_and(p, mask);
        const auto a    = wasm_u32x4_shr(p, 24);

        /**
         * @brief Multiplies all component lanes by one integer factor.
         */
        const auto product = [](v128_t c, int k) { return wasm_i32x4_mul(c, wasm_i32x4_splat(k)); };
        const auto lum =
            wasm_i32x4_add(wasm_i32x4_add(product(r, 54), product(g, 183)), product(b, 19));
        const auto base = wasm_i32x4_add(wasm_i32x4_splat(32768), product(lum, 256 - factor));

        /**
         * @brief Rounds and clamps four components against their individual alpha bytes.
         */
        const auto channel = [&](v128_t c) {
            const auto rounded = wasm_i32x4_shr(wasm_i32x4_add(base, product(c, factor * 256)), 16);
            return wasm_i32x4_max(wasm_i32x4_splat(0), wasm_i32x4_min(rounded, a));
        };
        const auto rg = wasm_v128_or(wasm_i32x4_shl(channel(r), 16), wasm_i32x4_shl(channel(g), 8));
        wasm_v128_store(
            output.data() + i, wasm_v128_or(wasm_v128_or(wasm_i32x4_shl(a, 24), rg), channel(b)));
#endif
    }
#endif
    for (; i < input.size(); ++i) {
        const auto pixel = input[i];
        const int  r = (pixel >> 16) & 255, g = (pixel >> 8) & 255, b = pixel & 255;
        const int  alpha = pixel >> 24;
        const int  base  = 32768 + (256 - factor) * (54 * r + 183 * g + 19 * b);

        /**
         * @brief Maps one premultiplied component through the Q16 accumulator.
         */
        const auto channel = [&](int c) {
            return static_cast<unsigned>(std::clamp((base + c * factor * 256) >> 16, 0, alpha));
        };
        output[i] = (pixel & 0xff000000u) | (channel(r) << 16) | (channel(g) << 8) | channel(b);
    }
}

}
