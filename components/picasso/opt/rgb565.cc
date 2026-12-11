/**
 * @file rgb565.cc
 * @brief Register-width RGB565 packing and expansion with native byte order.
 */
#include "rgb565.h"
#include "composite-opt.h"

#include <cstring>

#if defined(XOS_PICASSO_CAN_NEON)
#include <arm_neon.h>
#elif defined(XOS_PICASSO_CAN_SSE2)
#include <emmintrin.h>
#elif defined(XOS_PICASSO_CAN_WASM)
#include <wasm_simd128.h>
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Packs eight 5:6:5 words at a time and preserves the exact scalar rounding.
 * @param source Contiguous premultiplied source pixels.
 * @param bytes Destination bytes, with no extra alignment requirement.
 */
void Export565(std::span<const std::uint32_t> source, std::span<std::uint8_t> bytes) noexcept {
    std::size_t x = 0;
#if defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2) || defined(XOS_PICASSO_CAN_WASM)
    for (; x + 8 <= source.size(); x += 8) {
#if defined(XOS_PICASSO_CAN_NEON)
        const auto p = vld1q_u32(source.data() + x), q = vld1q_u32(source.data() + x + 4);

        /**
         * @brief Narrows two sets of low bytes into eight rounded component values.
         */
        const auto channel = [](uint32x4_t a, uint32x4_t b, unsigned maximum) {
            const auto c = vandq_u16(vcombine_u16(vmovn_u32(a), vmovn_u32(b)), vdupq_n_u16(255));
            const auto n = vmlaq_n_u16(vdupq_n_u16(128), c, maximum);
            return vshrq_n_u16(vaddq_u16(n, vshrq_n_u16(n, 8)), 8);
        };
        const auto r = channel(vshrq_n_u32(p, 16), vshrq_n_u32(q, 16), 31);
        const auto g = channel(vshrq_n_u32(p, 8), vshrq_n_u32(q, 8), 63);
        const auto packed =
            vorrq_u16(vorrq_u16(vshlq_n_u16(r, 11), vshlq_n_u16(g, 5)), channel(p, q, 31));
        std::memcpy(bytes.data() + 2 * x, &packed, 16);
#elif defined(XOS_PICASSO_CAN_SSE2)
        const auto p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source.data() + x));
        const auto q = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source.data() + x + 4));

        /**
         * @brief Packs low bytes into signed-safe halfwords for exact division by 255.
         */
        const auto channel = [](__m128i a, __m128i b, int maximum) {
            const auto mask = _mm_set1_epi32(255);
            const auto c    = _mm_packs_epi32(_mm_and_si128(a, mask), _mm_and_si128(b, mask));
            const auto n =
                _mm_add_epi16(_mm_set1_epi16(128), _mm_mullo_epi16(c, _mm_set1_epi16(maximum)));
            return _mm_srli_epi16(_mm_add_epi16(n, _mm_srli_epi16(n, 8)), 8);
        };
        const auto r      = channel(_mm_srli_epi32(p, 16), _mm_srli_epi32(q, 16), 31);
        const auto g      = channel(_mm_srli_epi32(p, 8), _mm_srli_epi32(q, 8), 63);
        const auto packed = _mm_or_si128(
            _mm_or_si128(_mm_slli_epi16(r, 11), _mm_slli_epi16(g, 5)), channel(p, q, 31));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(bytes.data() + 2 * x), packed);
#else
        const auto p = wasm_v128_load(source.data() + x), q = wasm_v128_load(source.data() + x + 4);

        /**
         * @brief Rounds two groups of component bytes onto a five- or six-bit scale.
         */
        const auto channel = [](v128_t a, v128_t b, int maximum) {
            const auto mask = wasm_i32x4_splat(255);
            const auto c = wasm_u16x8_narrow_i32x4(wasm_v128_and(a, mask), wasm_v128_and(b, mask));
            const auto n =
                wasm_i16x8_add(wasm_i16x8_splat(128), wasm_i16x8_mul(c, wasm_i16x8_splat(maximum)));
            return wasm_u16x8_shr(wasm_i16x8_add(n, wasm_u16x8_shr(n, 8)), 8);
        };
        const auto r = channel(wasm_u32x4_shr(p, 16), wasm_u32x4_shr(q, 16), 31);
        const auto g = channel(wasm_u32x4_shr(p, 8), wasm_u32x4_shr(q, 8), 63);
        wasm_v128_store(
            bytes.data() + 2 * x,
            wasm_v128_or(
                wasm_v128_or(wasm_i16x8_shl(r, 11), wasm_i16x8_shl(g, 5)), channel(p, q, 31)));
#endif
    }
#endif
    for (; x < source.size(); ++x) {
        const auto p      = source[x];
        const auto r      = (((p >> 16) & 255) * 31 + 127) / 255;
        const auto g      = (((p >> 8) & 255) * 63 + 127) / 255;
        const auto b      = ((p & 255) * 31 + 127) / 255;
        const auto packed = static_cast<std::uint16_t>((r << 11) | (g << 5) | b);
        std::memcpy(bytes.data() + 2 * x, &packed, sizeof(packed));
    }
}

/**
 * @brief Expands all possible packed words to the same values as nearest integer division.
 * @param bytes Native-endian, possibly unaligned source words.
 * @param target Matching opaque ARGB row.
 */
void Import565(std::span<const std::uint8_t> bytes, std::span<std::uint32_t> target) noexcept {
    /*
     * For a five-bit value v, (527v+23)/64 truncated equals round(255v/31).
     * The corresponding six-bit constants are 259 and 33. Constant-width
     * products let vectorizing compilers widen unaligned words without division.
     */
    for (std::size_t x = 0; x < target.size(); ++x) {
        std::uint16_t p;
        std::memcpy(&p, bytes.data() + 2 * x, sizeof(p));
        const unsigned r = ((p >> 11) * 527u + 23u) >> 6;
        const unsigned g = (((p >> 5) & 63) * 259u + 33u) >> 6;
        const unsigned b = ((p & 31) * 527u + 23u) >> 6;
        target[x]        = 0xff000000u | (r << 16) | (g << 8) | b;
    }
}

}
