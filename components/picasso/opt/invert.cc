/**
 * @file invert.cc
 * @brief Exact premultiplied inversion with native vector subtraction.
 */

#include "invert.h"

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
 * @brief Subtracts stored RGB from alpha without unpremultiplying pixels.
 * @param input Borrowed premultiplied ARGB values.
 * @param output Equally sized, identical or disjoint destination range.
 */
void InvertPixels(std::span<const std::uint32_t> input, std::span<std::uint32_t> output) noexcept {
    std::size_t i = 0;
#if defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2) || defined(XOS_PICASSO_CAN_WASM)
    for (; i + 4 <= input.size(); i += 4) {
#if defined(XOS_PICASSO_CAN_NEON)
        const auto packed = vld1q_u32(input.data() + i);
        const auto alpha  = vmulq_n_u32(vshrq_n_u32(packed, 24), 0x01010101u);
        const auto rgb    = vandq_u32(packed, vdupq_n_u32(0x00ffffffu));
        const auto result = vqsubq_u8(vreinterpretq_u8_u32(alpha), vreinterpretq_u8_u32(rgb));
        vst1q_u32(output.data() + i, vreinterpretq_u32_u8(result));
#elif defined(XOS_PICASSO_CAN_SSE2)
        const auto packed  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(input.data() + i));
        const auto alpha16 = _mm_srli_epi32(packed, 24);
        const auto alpha   = _mm_shufflehi_epi16(
            _mm_shufflelo_epi16(_mm_mullo_epi16(alpha16, _mm_set1_epi16(257)), 0xa0), 0xa0);
        const auto rgb = _mm_and_si128(packed, _mm_set1_epi32(0x00ffffff));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(output.data() + i), _mm_subs_epu8(alpha, rgb));
#else
        const auto packed = wasm_v128_load(input.data() + i);
        const auto alpha = wasm_i32x4_mul(wasm_u32x4_shr(packed, 24), wasm_i32x4_splat(0x01010101));
        const auto rgb   = wasm_v128_and(packed, wasm_i32x4_splat(0x00ffffff));
        wasm_v128_store(output.data() + i, wasm_u8x16_sub_sat(alpha, rgb));
#endif
    }
#endif
    for (; i < input.size(); ++i) {
        const auto pixel = input[i];
        const auto alpha = pixel >> 24;
        const auto r     = std::min(alpha, (pixel >> 16) & 255u);
        const auto g     = std::min(alpha, (pixel >> 8) & 255u);
        const auto b     = std::min(alpha, pixel & 255u);
        output[i]        = alpha * 0x01010101u - ((r << 16) | (g << 8) | b);
    }
}

}
