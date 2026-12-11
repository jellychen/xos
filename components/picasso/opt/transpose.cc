/**
 * @file transpose.cc
 * @brief Strided image transpose using square cache tiles and four-word register blocks.
 */
#include "transpose.h"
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
namespace {

#if defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2) || defined(XOS_PICASSO_CAN_WASM)
/**
 * @brief Converts four adjacent source vectors into four transposed destination vectors.
 * @param p First source word.
 * @param a Source row stride.
 * @param q First destination word.
 * @param b Destination row stride.
 */
void TransposeFour(
    const std::uint32_t* p,
    std::size_t          a,
    std::uint32_t*       q,
    std::size_t          b) noexcept {
#if defined(XOS_PICASSO_CAN_NEON)
    const auto even = vtrnq_u32(vld1q_u32(p), vld1q_u32(p + a));
    const auto odd  = vtrnq_u32(vld1q_u32(p + 2 * a), vld1q_u32(p + 3 * a));
    vst1q_u32(q, vcombine_u32(vget_low_u32(even.val[0]), vget_low_u32(odd.val[0])));
    vst1q_u32(q + b, vcombine_u32(vget_low_u32(even.val[1]), vget_low_u32(odd.val[1])));
    vst1q_u32(q + 2 * b, vcombine_u32(vget_high_u32(even.val[0]), vget_high_u32(odd.val[0])));
    vst1q_u32(q + 3 * b, vcombine_u32(vget_high_u32(even.val[1]), vget_high_u32(odd.val[1])));
#elif defined(XOS_PICASSO_CAN_SSE2)
    const auto r0 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
    const auto r1 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + a));
    const auto r2 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 2 * a));
    const auto r3 = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p + 3 * a));
    const auto lo = _mm_unpacklo_epi32(r0, r1), hi = _mm_unpackhi_epi32(r0, r1);
    const auto lo2 = _mm_unpacklo_epi32(r2, r3), hi2 = _mm_unpackhi_epi32(r2, r3);
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q), _mm_unpacklo_epi64(lo, lo2));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + b), _mm_unpackhi_epi64(lo, lo2));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 2 * b), _mm_unpacklo_epi64(hi, hi2));
    _mm_storeu_si128(reinterpret_cast<__m128i*>(q + 3 * b), _mm_unpackhi_epi64(hi, hi2));
#else
    const auto r0 = wasm_v128_load(p), r1 = wasm_v128_load(p + a);
    const auto r2 = wasm_v128_load(p + 2 * a), r3 = wasm_v128_load(p + 3 * a);
    const auto lo  = wasm_i32x4_shuffle(r0, r1, 0, 4, 1, 5),
               hi  = wasm_i32x4_shuffle(r0, r1, 2, 6, 3, 7);
    const auto lo2 = wasm_i32x4_shuffle(r2, r3, 0, 4, 1, 5),
               hi2 = wasm_i32x4_shuffle(r2, r3, 2, 6, 3, 7);
    wasm_v128_store(q, wasm_i64x2_shuffle(lo, lo2, 0, 2));
    wasm_v128_store(q + b, wasm_i64x2_shuffle(lo, lo2, 1, 3));
    wasm_v128_store(q + 2 * b, wasm_i64x2_shuffle(hi, hi2, 0, 2));
    wasm_v128_store(q + 3 * b, wasm_i64x2_shuffle(hi, hi2, 1, 3));
#endif
}
#endif
}

/**
 * @brief Bounds working source and destination tiles to 4 KiB each.
 * @param source Readable rectangle.
 * @param sourceStride Source row length in words.
 * @param target Transposed rectangle.
 * @param targetStride Output row length in words.
 * @param width Source width.
 * @param height Source height.
 */
void TransposePixels(
    std::span<const std::uint32_t> source,
    std::size_t                    sourceStride,
    std::span<std::uint32_t>       target,
    std::size_t                    targetStride,
    std::size_t                    width,
    std::size_t                    height) noexcept {
    constexpr std::size_t kTile = 32;
    for (std::size_t top = 0; top < height; top += kTile) {
        const auto bottom = std::min(top + kTile, height);
        for (std::size_t left = 0; left < width; left += kTile) {
            const auto right = std::min(left + kTile, width);
            auto       y     = top;
#if defined(XOS_PICASSO_CAN_NEON) || defined(XOS_PICASSO_CAN_SSE2) || defined(XOS_PICASSO_CAN_WASM)
            for (; bottom - y >= 4; y += 4) {
                auto x = left;
                for (; right - x >= 4; x += 4) {
                    TransposeFour(
                        source.data() + y * sourceStride + x,
                        sourceStride,
                        target.data() + x * targetStride + y,
                        targetStride);
                }
                for (; x < right; ++x) {
                    for (std::size_t i = 0; i < 4; ++i) {
                        target[x * targetStride + y + i] = source[(y + i) * sourceStride + x];
                    }
                }
            }
#endif
            for (; y < bottom; ++y) {
                for (auto x = left; x < right; ++x) {
                    target[x * targetStride + y] = source[y * sourceStride + x];
                }
            }
        }
    }
}
}
