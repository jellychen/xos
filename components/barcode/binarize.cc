/**
 * @file binarize.cc
 * @brief Packs thresholded luminance and adapts to uneven illumination.
 */

#include "binarize.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

#if defined(_MSC_VER) && !defined(__clang__) && (defined(_M_ARM64) || defined(_M_ARM64EC))
#include <arm64_neon.h>
#define NXR_BARCODE_NEON 1
#elif defined(__ARM_NEON) || defined(_M_ARM64) || defined(_M_ARM64EC)
#include <arm_neon.h>
#define NXR_BARCODE_NEON 1
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define NXR_BARCODE_SSE2 1
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

namespace XOS::Barcode::Detail {
namespace {

/**
 * @brief Infers a global black/white threshold using between-class variance.
 * @param image Borrowed luminance rows.
 * @return A luminance cutoff or -1 when all pixels have the same luminance.
 */
int FindThreshold(LuminanceView image) {
    // Sample across the frame with a varying row phase so narrow modules aren't skipped in
    // lockstep.
    std::array<int, 256> histogram{};
    const int            rowStep = std::max(1, image.height_ / 64);
    const int            colStep = std::max(1, image.width_ / 128);
    int                  phase   = 0;
    int                  count   = 0;
    int                  lumaSum = 0;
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

    // Compare chunks with a constant reference. Flat frames bypass matrix allocation and detection.
    const auto                     luma = image.pixels_[0];
    std::array<std::uint8_t, 1024> flat;
    flat.fill(luma);
    for (int y = 0; y < image.height_; ++y) {
        const auto* row = image.Row(y);
        for (int x = 0; x < image.width_; x += static_cast<int>(flat.size())) {
            const auto count      = std::min(flat.size(), std::size_t(image.width_ - x));
            const int  difference = std::memcmp(row + x, flat.data(), count);
            if (difference != 0) {
                return difference < 0 ? luma - 1 : luma;
            }
        }
    }
    return -1;
}

#if defined(NXR_BARCODE_NEON)
/**
 * @brief Packs two vectors of byte comparison results into a single word.
 * @param low Comparisons for the first 16 pixels.
 * @param high Comparisons for the next 16 pixels.
 * @return Bitmap with the first comparison at bit zero.
 */
std::uint32_t PackComparisons(uint8x16_t low, uint8x16_t high) noexcept {
    constexpr std::uint8_t kWeights[16] = {
        1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128};
    const auto weights  = vld1q_u8(kWeights);
    const auto lowBits  = vandq_u8(low, weights);
    const auto highBits = vandq_u8(high, weights);
    const auto lowSum   = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(lowBits)));
    const auto highSum  = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(highBits)));
    return std::uint32_t(vgetq_lane_u64(lowSum, 0)) |
           (std::uint32_t(vgetq_lane_u64(lowSum, 1)) << 8) |
           (std::uint32_t(vgetq_lane_u64(highSum, 0)) << 16) |
           (std::uint32_t(vgetq_lane_u64(highSum, 1)) << 24);
}
#endif

/**
 * @brief Packs 32 grayscale comparisons into one word with the first pixel at bit zero.
 * @param pixels At least 32 times Step consecutive luminance bytes.
 * @param threshold Inclusive cutoff for black pixels.
 * @tparam Step Pixel spacing, one at full resolution or two for the preview.
 * @return Bitmap of the black pixels.
 */
template <int Step>
std::uint32_t PackWord(const std::uint8_t* pixels, int threshold) noexcept {
#if defined(NXR_BARCODE_SSE2)
    // An unsigned pixel is at or below the cutoff when its saturated difference is zero.
    const auto cutoff = _mm_set1_epi8(static_cast<char>(threshold));
    auto       low    = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels));
    auto       high   = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 16));
    if constexpr (Step == 2) {
        // Isolate the even-numbered bytes and narrow each pair of vectors.
        const auto even   = _mm_set1_epi16(255);
        low               = _mm_packus_epi16(_mm_and_si128(low, even), _mm_and_si128(high, even));
        const auto third  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 32));
        const auto fourth = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 48));
        high = _mm_packus_epi16(_mm_and_si128(third, even), _mm_and_si128(fourth, even));
    }
    const auto zero = _mm_setzero_si128();
    return std::uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_subs_epu8(low, cutoff), zero))) |
           (std::uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_subs_epu8(high, cutoff), zero)))
            << 16);
#elif defined(NXR_BARCODE_NEON)
    const auto cutoff = vdupq_n_u8(static_cast<std::uint8_t>(threshold));
    if constexpr (Step == 2) {
        return PackComparisons(
            vcleq_u8(vld2q_u8(pixels).val[0], cutoff),
            vcleq_u8(vld2q_u8(pixels + 32).val[0], cutoff));
    }
    return PackComparisons(
        vcleq_u8(vld1q_u8(pixels), cutoff), vcleq_u8(vld1q_u8(pixels + 16), cutoff));
#elif defined(__wasm_simd128__)
    if constexpr (Step == 2) {
        const auto cutoff = wasm_i8x16_splat(static_cast<std::int8_t>(threshold));
        const auto low    = wasm_i8x16_shuffle(
            wasm_v128_load(pixels),
            wasm_v128_load(pixels + 16),
            0,
            2,
            4,
            6,
            8,
            10,
            12,
            14,
            16,
            18,
            20,
            22,
            24,
            26,
            28,
            30);
        const auto high = wasm_i8x16_shuffle(
            wasm_v128_load(pixels + 32),
            wasm_v128_load(pixels + 48),
            0,
            2,
            4,
            6,
            8,
            10,
            12,
            14,
            16,
            18,
            20,
            22,
            24,
            26,
            28,
            30);
        return wasm_i8x16_bitmask(wasm_u8x16_le(low, cutoff)) |
               (wasm_i8x16_bitmask(wasm_u8x16_le(high, cutoff)) << 16);
    }
    const auto cutoff = wasm_i8x16_splat(static_cast<std::int8_t>(threshold));
    const auto low    = wasm_u8x16_le(wasm_v128_load(pixels), cutoff);
    const auto high   = wasm_u8x16_le(wasm_v128_load(pixels + 16), cutoff);
    return wasm_i8x16_bitmask(low) | (wasm_i8x16_bitmask(high) << 16);
#else
    std::uint32_t word = 0;
    for (int x = 0; x < 32; ++x) {
        word |= std::uint32_t(pixels[x * Step] <= threshold) << x;
    }
    return word;
#endif
}

/**
 * @brief Packs 32 luminance comparisons using four consecutive 8-pixel cutoffs.
 * @param pixels At least 32 consecutive luminance bytes.
 * @param cutoffs Four exclusive luminance cutoffs.
 * @return Packed black pixels in little-bit order.
 */
std::uint32_t PackLocalWord(const std::uint8_t* pixels, const int* cutoffs) noexcept {
#if defined(NXR_BARCODE_SSE2)
    const auto c0     = _mm_set1_epi8(static_cast<char>(cutoffs[0]));
    const auto c1     = _mm_set1_epi8(static_cast<char>(cutoffs[1]));
    const auto c2     = _mm_set1_epi8(static_cast<char>(cutoffs[2]));
    const auto c3     = _mm_set1_epi8(static_cast<char>(cutoffs[3]));
    const auto low    = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels));
    const auto high   = _mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels + 16));
    const auto zero   = _mm_setzero_si128();
    const auto loBits = _mm_subs_epu8(_mm_unpacklo_epi64(c0, c1), low);
    const auto hiBits = _mm_subs_epu8(_mm_unpacklo_epi64(c2, c3), high);
    return ~(
        std::uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(loBits, zero))) |
        (std::uint32_t(_mm_movemask_epi8(_mm_cmpeq_epi8(hiBits, zero))) << 16));
#elif defined(NXR_BARCODE_NEON)
    const auto c0 = vdup_n_u8(static_cast<std::uint8_t>(cutoffs[0]));
    const auto c1 = vdup_n_u8(static_cast<std::uint8_t>(cutoffs[1]));
    const auto c2 = vdup_n_u8(static_cast<std::uint8_t>(cutoffs[2]));
    const auto c3 = vdup_n_u8(static_cast<std::uint8_t>(cutoffs[3]));
    return PackComparisons(
        vcltq_u8(vld1q_u8(pixels), vcombine_u8(c0, c1)),
        vcltq_u8(vld1q_u8(pixels + 16), vcombine_u8(c2, c3)));
#elif defined(__wasm_simd128__)
    constexpr std::uint64_t kReplicate = 0x0101010101010101ULL;
    const auto loCutoffs = wasm_i64x2_make(cutoffs[0] * kReplicate, cutoffs[1] * kReplicate);
    const auto hiCutoffs = wasm_i64x2_make(cutoffs[2] * kReplicate, cutoffs[3] * kReplicate);
    const auto low       = wasm_u8x16_lt(wasm_v128_load(pixels), loCutoffs);
    const auto high      = wasm_u8x16_lt(wasm_v128_load(pixels + 16), hiCutoffs);
    return wasm_i8x16_bitmask(low) | (wasm_i8x16_bitmask(high) << 16);
#else
    std::uint32_t word = 0;
    for (int x = 0; x < 32; ++x) {
        word |= std::uint32_t(pixels[x] < cutoffs[x / 8]) << x;
    }
    return word;
#endif
}

/**
 * @brief Tile width and height for local thresholds, measured in pixels.
 */
constexpr int kTile = 8;

/**
 * @brief Minimum local contrast required to distinguish black from white.
 */
constexpr int kMinRange = 24;

/**
 * @brief Finds the luminance range over an 8-by-8 tile.
 * @param image Validated luminance rows.
 * @param left First pixel column of the tile.
 * @param top First pixel row of the tile.
 * @return Maximum luminance in the high byte and minimum in the low byte.
 */
std::uint16_t TileRange(LuminanceView image, int left, int top) noexcept {
#if defined(NXR_BARCODE_NEON) && (defined(__aarch64__) || defined(_M_ARM64) || defined(_M_ARM64EC))
    auto low  = vld1_u8(image.Row(top) + left);
    auto high = low;
    for (int dy = 1; dy < kTile; ++dy) {
        const auto pixels = vld1_u8(image.Row(top + dy) + left);
        low               = vmin_u8(low, pixels);
        high              = vmax_u8(high, pixels);
    }
    return static_cast<std::uint16_t>((int(vmaxv_u8(high)) << 8) | vminv_u8(low));
#else
    int low  = 255;
    int high = 0;
    for (int dy = 0; dy < kTile; ++dy) {
        const auto* tile = image.Row(top + dy) + left;
        for (int dx = 0; dx < kTile; ++dx) {
            low  = std::min(low, int(tile[dx]));
            high = std::max(high, int(tile[dx]));
        }
    }
    return static_cast<std::uint16_t>((high << 8) | low);
#endif
}

}  // namespace

/**
 * @brief Estimates a global threshold before any frame-sized allocation.
 * @param image Validated luminance rows.
 * @return Inclusive cutoff or -1 for a flat frame.
 */
int GlobalThreshold(LuminanceView image) {
    return FindThreshold(image);
}

/**
 * @brief Packs a global threshold into the provided matrix.
 * @param image Validated luminance rows.
 * @param threshold Inclusive cutoff for black pixels.
 * @param matrix Same-size destination.
 * @return True when there are black and white pixels.
 */
bool BinarizeGlobal(LuminanceView image, int threshold, BitMatrix& matrix) {
    // Track whether both classes appear so a one-color matrix needs no finder scan.
    std::uint32_t anyBlack = 0;
    std::uint32_t anyWhite = 0;
    for (int y = 0; y < image.height_; ++y) {
        const auto* pixels = image.Row(y);
        auto*       words  = matrix.RowWords(y);
        int         x      = 0;
        for (; x <= image.width_ - 32; x += 32) {
            const auto word = PackWord<1>(pixels + x, threshold);
            *words++        = word;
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
 * @brief Packs every other row and column directly into a smaller scan matrix.
 * @param image Full-resolution luminance rows.
 * @param threshold Inclusive cutoff for black pixels.
 * @param matrix Half-resolution destination.
 */
void BinarizePreview(LuminanceView image, int threshold, BitMatrix& matrix) {
    const int width  = image.width_ / 2;
    const int height = image.height_ / 2;
    for (int y = 0; y < height; ++y) {
        const auto* row   = image.Row(2 * y);
        auto*       words = matrix.RowWords(y);
        int         x     = 0;
        for (; x <= width - 32; x += 32) {
            *words++ = PackWord<2>(row + 2 * x, threshold);
        }
        if (x < width) {
            std::uint32_t tail = 0;
            for (int bit = 0; bit < width - x; ++bit) {
                tail |= std::uint32_t(row[2 * (x + bit)] <= threshold) << bit;
            }
            *words = tail;
        }
    }
}

/**
 * @brief Packs thresholds based on rolling averages of nearby black points.
 * @param image Validated luminance rows at least five tiles wide and high.
 * @param matrix Same-size destination.
 */
void BinarizeLocal(LuminanceView image, BitMatrix& matrix) {
    // Store the minimum and maximum as two bytes per tile.
    const int                  cols = (image.width_ + kTile - 1) / kTile;
    const int                  rows = (image.height_ + kTile - 1) / kTile;
    std::vector<std::uint16_t> ranges(static_cast<std::size_t>(cols) * rows);
    for (int ty = 0; ty < rows; ++ty) {
        auto*     range = ranges.data() + static_cast<std::size_t>(ty) * cols;
        const int top   = std::min(ty * kTile, image.height_ - kTile);
        for (int tx = 0; tx < cols; ++tx) {
            const int left = std::min(tx * kTile, image.width_ - kTile);
            range[tx]      = TileRange(image, left, top);
        }
    }

    // Use a separable five-tile minimum and maximum. The midpoint stays between black
    // and white even when a window contains far more pixels of one class.
    std::vector<std::uint8_t> lows(cols);
    std::vector<std::uint8_t> highs(cols);
    std::vector<int>          cutoffs(cols);
    for (int ty = 0; ty < rows; ++ty) {
        const int   top   = std::clamp(ty - 2, 0, rows - 5);
        const auto* range = ranges.data() + static_cast<std::size_t>(top) * cols;
        for (int x = 0; x < cols; ++x) {
            int low  = 255;
            int high = 0;
            for (int dy = 0; dy < 5; ++dy) {
                const int pair = range[dy * cols + x];
                low            = std::min(low, pair & 255);
                high           = std::max(high, pair >> 8);
            }
            lows[x]  = static_cast<std::uint8_t>(low);
            highs[x] = static_cast<std::uint8_t>(high);
        }
        for (int tx = 0; tx < cols; ++tx) {
            const int left = std::clamp(tx - 2, 0, cols - 5);
            int       low  = 255;
            int       high = 0;
            for (int dx = 0; dx < 5; ++dx) {
                low  = std::min(low, int(lows[left + dx]));
                high = std::max(high, int(highs[left + dx]));
            }
            cutoffs[tx] = high - low >= kMinRange ? (low + high) / 2 : low;
        }
        const int end = std::min((ty + 1) * kTile, image.height_);
        for (int y = ty * kTile; y < end; ++y) {
            const auto* pixels    = image.Row(y);
            auto*       words     = matrix.RowWords(y);
            const int   fullWords = image.width_ / 32;
            for (int word = 0; word < fullWords; ++word) {
                words[word] = PackLocalWord(pixels + word * 32, cutoffs.data() + word * 4);
            }

            // A partial word may end at the final byte of the input span.
            const int tail = image.width_ % 32;
            if (tail != 0) {
                std::uint32_t word = 0;
                for (int bit = 0; bit < tail; ++bit) {
                    word |= std::uint32_t(
                                pixels[fullWords * 32 + bit] < cutoffs[fullWords * 4 + bit / kTile])
                            << bit;
                }
                words[fullWords] = word;
            }
        }
    }
}

}  // namespace XOS::Barcode::Detail
