/**
 * @file row-match.cc
 * @brief Verifies repeated scanlines in register blocks with an exact strided fallback.
 */

#include "row-match.h"
#include "composite-opt.h"
#include "row-match-sme.h"
#include "../images/image.h"

#include <cstring>

#if defined(XOS_PICASSO_CAN_NEON) && defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Compares a strided raster to a single packed reference scanline.
 * @param pixels Read-only words including inter-row padding.
 * @param stride Physical row stride in words.
 * @param height Number of visible rows.
 * @param row Exact reference scanline.
 * @return True when all visible bytes are equal.
 */
bool PixelsMatchRow(
    std::span<const std::uint32_t> pixels,
    std::size_t                    stride,
    int                            height,
    std::span<const std::uint32_t> row) noexcept {
    int y = 0;
#if defined(XOS_PICASSO_CAN_NEON) && defined(__aarch64__)
    /*
     * Share each 128-byte reference block between sixteen input rows. Independent
     * accumulators preserve all differing bits and expose instruction parallelism.
     */
    constexpr int         kRows  = 16;
    constexpr std::size_t kWords = 32;
    for (; height - y >= kRows; y += kRows) {
        const auto* base = pixels.data() + static_cast<std::size_t>(y) * stride;
        uint32x4_t  different[4]{};
        std::size_t x = 0;
        for (; row.size() - x >= kWords; x += kWords) {
            uint32x4_t expected[8];
            for (int i = 0; i < 8; ++i) {
                expected[i] = vld1q_u32(row.data() + x + 4 * i);
            }
            for (int r = 0; r < kRows; ++r) {
                const auto* p = base + r * stride + x;
                for (int i = 0; i < 8; ++i) {
                    different[i % 4] =
                        vorrq_u32(different[i % 4], veorq_u32(vld1q_u32(p + 4 * i), expected[i]));
                }
            }
        }
        if (vmaxvq_u32(vorrq_u32(
                vorrq_u32(different[0], different[1]), vorrq_u32(different[2], different[3])))) {
            return false;
        }
        if (x != row.size()) {
            for (int r = 0; r < kRows; ++r) {
                if (std::memcmp(
                        base + r * stride + x, row.data() + x, row.subspan(x).size_bytes()) != 0) {
                    return false;
                }
            }
        }
    }
#endif
    for (; y < height; ++y) {
        if (std::memcmp(
                pixels.data() + static_cast<std::size_t>(y) * stride,
                row.data(),
                row.size_bytes()) != 0) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Selects exact row-template, streaming-vector or byte comparison for this input.
 * @param source Readable input, with padding between rows if present.
 * @param saved Packed reference row or packed reference raster.
 * @return True when all visible pixels match.
 */
bool MatchesSavedPixels(const Image& source, const Image& saved) noexcept {
    if (saved.Height() == 1 && source.Height() > 1) {
        return PixelsMatchRow(
            source.Pixels(), source.StridePixels(), source.Height(), saved.Row(0));
    }
    const bool packed = source.RowBytes() == saved.RowBytes();
#if defined(XOS_PICASSO_CAN_MATCH_SME)
    /*
     * Amortize entry and exit from streaming mode on larger dense images.
     * Flatten equal packed strides so the hot loop needs no row-tail predicates.
     */
    constexpr std::size_t kStreamingWords = 16384;
    if (saved.Pixels().size() >= kStreamingWords && SupportsRasterSme()) {
        return MatchRasterSme(
            source.Pixels().data(),
            source.StridePixels(),
            saved.Pixels().data(),
            saved.StridePixels(),
            packed ? saved.Pixels().size() : static_cast<std::size_t>(source.Width()),
            packed ? 1 : source.Height());
    }
#endif
    if (packed) {
        return std::memcmp(
                   source.Pixels().data(), saved.Pixels().data(), saved.Pixels().size_bytes()) == 0;
    }
    for (int y = 0; y < source.Height(); ++y) {
        if (std::memcmp(source.Row(y).data(), saved.Row(y).data(), saved.RowBytes()) != 0) {
            return false;
        }
    }
    return true;
}

}
