/**
 * @file binarize.cc
 * @brief Packs thresholded luminance and adapts to uneven illumination.
 */

// Local thresholding is adapted from ZXing's HybridBinarizer (Copyright 2010 ZXing authors).
// Licensed under Apache-2.0. See third-party/zxing-COPYING.

#include "binarize.h"

#include <algorithm>
#include <array>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#elif defined(__ARM_NEON) || defined(_M_ARM64)
#include <arm_neon.h>
#endif

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Infers a global black/white threshold using between-class variance.
 * @param image Borrowed luminance rows.
 * @return A luminance cutoff or -1 when all pixels have the same luminance.
 */
int FindThreshold(LuminanceView image) {
    // Sample across the frame with a varying row phase so narrow modules aren't skipped in lockstep.
    std::array<int, 256> histogram{};
    const int rowStep   = std::max(1, image.height_ / 64);
    const int colStep   = std::max(1, image.width_ / 128);
    int       phase     = 0;
    int       count     = 0;
    int       lumaSum   = 0;
    for (int y = 0; y < image.height_; y += rowStep) {
        const auto* row = image.Row(y);
        for (int x = phase; x < image.width_; x += colStep) {
            ++histogram[row[x]];
            ++count;
            lumaSum += row[x];
        }
        phase = (phase + 1) % colStep;
    }

    // Compare weighted class means without dividing to obtain a separate mean for each class.
    int    lowCount       = 0;
    int    lowSum         = 0;
    double bestVariance   = 0;
    int    firstThreshold = 0;
    int    lastThreshold  = 0;
    for (int luma = 0; luma < 255; ++luma) {
        lowCount += histogram[luma];
        lowSum += histogram[luma] * luma;
        if (lowCount == 0 || lowCount == count) {
            continue;
        }
        const double delta    = double(lowSum) * count - double(lumaSum) * lowCount;
        const double variance = delta * delta / (double(lowCount) * (count - lowCount));
        if (variance > bestVariance) {
            bestVariance   = variance;
            firstThreshold = luma;
        }
        if (variance == bestVariance) {
            lastThreshold = luma;
        }
    }
    if (bestVariance > 0) {
        return (firstThreshold + lastThreshold) / 2;
    }

    // Verify a flat sample at full resolution before skipping the frame.
    const auto luma = image.pixels_[0];
    for (int y = 0; y < image.height_; ++y) {
        const auto* row = image.Row(y);
        if (!std::all_of(row, row + image.width_, [luma](auto value) { return value == luma; })) {
            return luma == 255 ? 254 : luma;
        }
    }
    return -1;
}

/**
 * @brief Packs 32 grayscale comparisons into one word with the first pixel at bit zero.
 * @param pixels At least 32 consecutive luminance bytes.
 * @param threshold Inclusive cutoff for black pixels.
 * @return Bitmap of the black pixels.
 */
std::uint32_t PackWord(const std::uint8_t* pixels, int threshold) noexcept {
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    // An unsigned pixel is at or below the cutoff when its saturated difference is zero.
    const auto cutoff = _mm_set1_epi8(static_cast<char>(threshold));
    const auto low    = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels));
    const auto high   = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 16));
    const auto zero   = _mm_setzero_si128();
    return std::uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_subs_epu8(low, cutoff), zero))) |
        (std::uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_subs_epu8(high, cutoff), zero))) << 16);
#elif defined(__ARM_NEON) || defined(_M_ARM64)
    // Give each comparison its bit weight, then sum each group of eight lanes.
    constexpr std::uint8_t kWeights[16] = {1, 2, 4, 8, 16, 32, 64, 128,
                                           1, 2, 4, 8, 16, 32, 64, 128};
    const auto weights = vld1q_u8(kWeights);
    const auto cutoff  = vdupq_n_u8(static_cast<std::uint8_t>(threshold));
    const auto low     = vandq_u8(vcleq_u8(vld1q_u8(pixels), cutoff), weights);
    const auto high    = vandq_u8(vcleq_u8(vld1q_u8(pixels + 16), cutoff), weights);
    const auto lowSum  = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(low)));
    const auto highSum = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(high)));
    return std::uint32_t(vgetq_lane_u64(lowSum, 0)) |
        (std::uint32_t(vgetq_lane_u64(lowSum, 1)) << 8) |
        (std::uint32_t(vgetq_lane_u64(highSum, 0)) << 16) |
        (std::uint32_t(vgetq_lane_u64(highSum, 1)) << 24);
#else
    // This path also serves WebAssembly and native CPUs without a baseline SIMD implementation.
    std::uint32_t word = 0;
    for (int x = 0; x < 32; ++x) {
        word |= std::uint32_t(pixels[x] <= threshold) << x;
    }
    return word;
#endif
}

/**
 * @brief Tile width and height for local thresholds, measured in pixels.
 */
constexpr int kTile = 8;

/**
 * @brief Luminance range below which a tile borrows its neighbors' black point.
 */
constexpr int kMinRange = 24;

}  // namespace

/**
 * @brief Packs a global threshold into the provided matrix.
 * @param image Validated luminance rows.
 * @param matrix Same-size destination.
 * @return True when there are black and white pixels.
 */
bool BinarizeGlobal(LuminanceView image, zxing::BitMatrix& matrix) {
    const int threshold = FindThreshold(image);
    if (threshold < 0) {
        return false;
    }

    // Track whether both classes appear so a one-color matrix needs no finder scan.
    std::uint32_t anyBlack = 0;
    std::uint32_t anyWhite = 0;
    for (int y = 0; y < image.height_; ++y) {
        const auto* pixels = image.Row(y);
        auto*       words  = matrix.rowWords(y);
        int         x      = 0;
        for (; x <= image.width_ - 32; x += 32) {
            const auto word = PackWord(pixels + x, threshold);
            *words++ = word;
            anyBlack |= word;
            anyWhite |= ~word;
        }
        if (x < image.width_) {
            const int     remaining = image.width_ - x;
            std::uint32_t word      = 0;
            for (int bit = 0; bit < remaining; ++bit) {
                word |= std::uint32_t(pixels[x + bit] <= threshold) << bit;
            }
            *words = word;
            anyBlack |= word;
            anyWhite |= ((std::uint32_t{1} << remaining) - 1) ^ word;
        }
    }
    return anyBlack != 0 && anyWhite != 0;
}

/**
 * @brief Packs thresholds based on rolling averages of nearby black points.
 * @param image Validated luminance rows at least five tiles wide and high.
 * @param matrix Same-size destination.
 */
void BinarizeLocal(LuminanceView image, zxing::BitMatrix& matrix) {
    // Use full tiles to estimate black points even at the right and bottom image edges.
    const int cols = (image.width_ + kTile - 1) / kTile;
    const int rows = (image.height_ + kTile - 1) / kTile;
    std::vector<std::uint8_t> points(static_cast<std::size_t>(cols) * rows);
    for (int ty = 0; ty < rows; ++ty) {
        auto*     point = points.data() + static_cast<std::size_t>(ty) * cols;
        const int top   = std::min(ty * kTile, image.height_ - kTile);
        for (int tx = 0; tx < cols; ++tx) {
            const int left = std::min(tx * kTile, image.width_ - kTile);
            int       sum  = 0;
            int       low  = 255;
            int       high = 0;
            for (int dy = 0; dy < kTile; ++dy) {
                const auto* tile = image.Row(top + dy) + left;
                for (int dx = 0; dx < kTile; ++dx) {
                    sum += tile[dx];
                    low  = std::min(low, int(tile[dx]));
                    high = std::max(high, int(tile[dx]));
                }
            }
            int blackPoint = sum / (kTile * kTile);
            if (high - low <= kMinRange) {
                blackPoint = low / 2;
                if (ty > 0 && tx > 0) {
                    const auto* previous = point - cols;
                    const int   neighbor =
                        (previous[tx] + 2 * point[tx - 1] + previous[tx - 1]) / 4;
                    if (low < neighbor) {
                        blackPoint = neighbor;
                    }
                }
            }
            point[tx] = static_cast<std::uint8_t>(blackPoint);
        }
    }

    // Sum five neighboring rows once per tile band. Slide the horizontal window one column
    // at a time and directly pack each tile into its byte within the output word.
    std::vector<int> vertical(cols);
    std::vector<int> cutoffs(cols);
    for (int ty = 0; ty < rows; ++ty) {
        const int top = std::clamp(ty - 2, 0, rows - 5);
        for (int x = 0; x < cols; ++x) {
            const auto* point = points.data() + static_cast<std::size_t>(top) * cols + x;
            vertical[x] = point[0] + point[cols] + point[2 * cols] + point[3 * cols] + point[4 * cols];
        }
        int sum = vertical[0] + vertical[1] + vertical[2] + vertical[3] + vertical[4];
        for (int tx = 0; tx < cols; ++tx) {
            if (tx > 2 && tx < cols - 2) {
                sum += vertical[tx + 2] - vertical[tx - 3];
            }
            cutoffs[tx] = sum / 25;
        }
        const int end = std::min((ty + 1) * kTile, image.height_);
        for (int y = ty * kTile; y < end; ++y) {
            const auto* pixels = image.Row(y);
            auto*       words  = matrix.rowWords(y);
            for (int tx = 0; tx < cols; tx += 4) {
                std::uint32_t word = 0;
                for (int sub = 0; sub < 4 && tx + sub < cols; ++sub) {
                    const int cutoff = cutoffs[tx + sub];
                    const int x     = (tx + sub) * kTile;
                    const int count = std::min(kTile, image.width_ - x);
                    for (int bit = 0; bit < count; ++bit) {
                        word |= std::uint32_t(pixels[x + bit] <= cutoff) << (sub * kTile + bit);
                    }
                }
                *words++ = word;
            }
        }
    }
}

}  // namespace XOS::Barcode::Detail
