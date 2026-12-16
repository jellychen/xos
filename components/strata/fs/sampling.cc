/**
 * @file sampling.cc
 * @brief Exact histogram sampling ahead of Zstandard or DEFLATE compression.
 */

#include "byte-scan.h"

#include "cpu.h"

#include <array>

#if defined(STRATA_CPU_SSE2)
#include <emmintrin.h>
#endif

#ifndef STRATA_NO_COMPRESSION
namespace XOS::Strata::Detail {

namespace {

/*
 * Four independent banks keep repeated bytes from serializing all increments.
 * There are exactly 2048 samples. A bin fits in 16 bits, its square in 32.
 */
using Histogram = std::array<std::array<std::uint16_t, 256>, 4>;

/**
 * @brief Sum squared deviations from eight samples per bin.
 * @param counts Four equally sized banks covering the same byte alphabet.
 * @return Integer score identical to the original one-bank histogram.
 */
int Score(const Histogram& counts) noexcept {
#if defined(STRATA_CPU_SSE2)
    auto sum = _mm_setzero_si128();
    for (unsigned i = 0; i < 256; i += 8) {
        const auto load = [&](unsigned bank) {
            return _mm_loadu_si128(reinterpret_cast<const __m128i*>(&counts[bank][i]));
        };
        const auto bins =
            _mm_add_epi16(_mm_add_epi16(load(0), load(1)), _mm_add_epi16(load(2), load(3)));
        const auto delta = _mm_sub_epi16(bins, _mm_set1_epi16(8));
        sum              = _mm_add_epi32(sum, _mm_madd_epi16(delta, delta));
    }
    sum = _mm_add_epi32(sum, _mm_srli_si128(sum, 8));
    return _mm_cvtsi128_si32(_mm_add_epi32(sum, _mm_srli_si128(sum, 4)));
#else
    int sum = 0;
    for (unsigned i = 0; i < 256; ++i) {
        const int delta = counts[0][i] + counts[1][i] + counts[2][i] + counts[3][i] - 8;
        sum += delta * delta;
    }
    return sum;
#endif
}

}

/**
 * @brief Sample the byte distribution to avoid deflating high-entropy pages.
 * @param bytes Borrowed page bytes.
 * @return True when compression should be attempted.
 */
bool TryCompression(ByteView bytes) noexcept {
    if (bytes.size() < 32) {
        return false;
    }

    if (bytes.size() < 4096) {
        /*
         * A short prefix left by an unaligned truncate is often incompressible.
         * Count equal byte pairs in one pass. Require a margin over the expected
         * n*(n-1)/512 pairs of uniform bytes before paying the DEFLATE setup cost.
         */
        std::array<std::uint16_t, 256> counts{};
        std::size_t                    pairs = 0;
        for (auto byte : bytes) {
            pairs += counts[byte]++;
        }
        const auto size = bytes.size();
        return pairs > size * (size - 1) / 512 + size / 4;
    }

    /*
     * Sample four windows. Uniform histograms rarely pay for a deflate pass.
     * A false negative only affects size. Page contents always remain lossless.
     */
    /*
     * The first window contributes all 65 bytes. A single bin with at
     * least 65 hits already gives (65 - 8)^2 > 3200, regardless of the rest.
     */
    if (bytes[0] == bytes[64] && CommonPrefix(bytes.data(), bytes.data() + 1, 64) == 64) {
        return true;
    }

    Histogram histogram{};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto* sample = bytes.data() + i * (bytes.size() - 512) / 3;
        for (std::size_t j = 0; j < 512; j += 4) {
            ++histogram[0][sample[j]];
            ++histogram[1][sample[j + 1]];
            ++histogram[2][sample[j + 2]];
            ++histogram[3][sample[j + 3]];
        }
    }
    return Score(histogram) > 3200;
}

}
#endif
