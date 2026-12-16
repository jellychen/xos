/**
 * @file byte-scan.cc
 * @brief Bounded prefix, suffix and zero-tail scanning with portable short tails.
 */

#include "byte-scan.h"

#include "cpu.h"

#include <bit>
#include <cstring>

#if defined(STRATA_CPU_NEON)
#if defined(_MSC_VER) && !defined(__clang__)
#include <arm64_neon.h>
#else
#include <arm_neon.h>
#endif
#elif defined(STRATA_CPU_AVX2) || defined(STRATA_CPU_SSE2)
#include <immintrin.h>
#endif

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Finish an incomplete vector or scan a portable build.
 * @tparam Reverse Scan backward from one past the end.
 * @tparam Zero Compare to zero without reading a second range.
 * @param a Reference position in the candidate.
 * @param b Reference position in the source, unused in zero mode.
 * @param size Maximum accessible bytes in the requested direction.
 * @param done Number of verified bytes.
 * @return Total length of the matching run.
 */
template <bool Reverse, bool Zero>
std::size_t
Tail(const unsigned char* a, const unsigned char* b, std::size_t size, std::size_t done) noexcept {
    while (done < size) {
        const auto offset =
            Reverse ? -1 - static_cast<std::ptrdiff_t>(done) : static_cast<std::ptrdiff_t>(done);
        if (a[offset] != (Zero ? 0 : b[offset])) {
            break;
        }
        ++done;
    }
    return done;
}

#if defined(STRATA_CPU_AVX2)
/**
 * @brief Compare complete AVX2 vectors with unaligned loads.
 * @tparam Reverse Scan backward from one past the end.
 * @tparam Zero Compare to zero without a second load.
 * @param a Candidate position.
 * @param b Source position, unused for zero scans.
 * @param size Available bytes.
 * @return Exact match length, including a possible partial final vector.
 */
template <bool Reverse, bool Zero>
STRATA_TARGET_CPU("avx2")
std::size_t Wide(const unsigned char* a, const unsigned char* b, std::size_t size) noexcept {
    std::size_t done = 0;
    for (; size - done >= 32; done += 32) {
        const auto offset =
            Reverse ? -static_cast<std::ptrdiff_t>(done + 32) : static_cast<std::ptrdiff_t>(done);
        const auto x    = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(a + offset));
        const auto y    = Zero ? _mm256_setzero_si256()
                               : _mm256_loadu_si256(reinterpret_cast<const __m256i*>(b + offset));
        const auto diff = ~static_cast<unsigned>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(x, y)));
        if (diff) {
            return done + (Reverse ? std::countl_zero(diff) : std::countr_zero(diff));
        }
    }
    return Tail<Reverse, Zero>(a, b, size, done);
}
#endif

/**
 * @brief Compare only complete vectors and stop exactly at the first differing byte.
 * @tparam Reverse Scan backward from one past the end.
 * @tparam Zero Compare to zero without a second load.
 * @param a Candidate position.
 * @param b Source position, unused for zero scans.
 * @param size Available bytes.
 * @return Exact length of the matching run.
 */
template <bool Reverse, bool Zero>
std::size_t Scan(const unsigned char* a, const unsigned char* b, std::size_t size) noexcept {
#if defined(STRATA_CPU_AVX2)
    if (size >= 32 && UseAvx2()) {
        return Wide<Reverse, Zero>(a, b, size);
    }
#endif
    std::size_t done = 0;
#if defined(STRATA_CPU_NEON) || defined(STRATA_CPU_SSE2)
    for (; size - done >= 16; done += 16) {
        const auto offset =
            Reverse ? -static_cast<std::ptrdiff_t>(done + 16) : static_cast<std::ptrdiff_t>(done);
#if defined(STRATA_CPU_NEON)
        const auto x    = vld1q_u8(a + offset);
        const auto y    = Zero ? vdupq_n_u8(0) : vld1q_u8(b + offset);
        const auto diff = Zero ? x : veorq_u8(x, y);
        const auto mask = vreinterpret_u64_u8(vorr_u8(vget_low_u8(diff), vget_high_u8(diff)));
        if (vget_lane_u64(mask, 0)) {
            /*
             * Only the mismatching vector needs a byte-level scan.
             */
            return Tail<Reverse, Zero>(a, b, size, done);
        }
#else
        const auto x    = _mm_loadu_si128(reinterpret_cast<const __m128i*>(a + offset));
        const auto y    = Zero ? _mm_setzero_si128()
                               : _mm_loadu_si128(reinterpret_cast<const __m128i*>(b + offset));
        const auto diff = static_cast<std::uint16_t>(~_mm_movemask_epi8(_mm_cmpeq_epi8(x, y)));
        if (diff) {
            return done + (Reverse ? std::countl_zero(diff) : std::countr_zero(diff));
        }
#endif
    }
#endif
    return Tail<Reverse, Zero>(a, b, size, done);
}

}

/**
 * @brief Extend forward from a candidate anchor.
 * @param first Start of the new candidate.
 * @param second Start of the verified source.
 * @param size Accessible bytes in both ranges.
 * @return Identical leading bytes.
 */
std::size_t
CommonPrefix(const unsigned char* first, const unsigned char* second, std::size_t size) noexcept {
    return Scan<false, false>(first, second, size);
}

/**
 * @brief Extend backward from a candidate anchor.
 * @param first End of the new candidate.
 * @param second End of the verified source.
 * @param size Accessible bytes before both pointers.
 * @return Identical trailing bytes.
 */
std::size_t
CommonSuffix(const unsigned char* first, const unsigned char* second, std::size_t size) noexcept {
    return Scan<true, false>(first, second, size);
}

/**
 * @brief Skip unallocated bytes at the end of a sparse page.
 * @param bytes Plaintext before compression or encryption.
 * @return Exact prefix length without terminal zeroes.
 */
std::size_t StoredPrefix(ByteView bytes) noexcept {
    if (bytes.empty() || bytes.back()) {
        return bytes.size();
    }
    return bytes.size() - Scan<true, true>(bytes.data() + bytes.size(), nullptr, bytes.size());
}

/**
 * @brief Hash bounded content anchors selected by the binary page signature.
 * @param bytes Page no larger than 64 KiB.
 * @param anchors Output signatures with a 16-bit byte offset in the low bits.
 * @return Number of signatures written, in strictly increasing offset order.
 */
unsigned ContentAnchors(ByteView bytes, std::span<std::uint64_t> anchors) noexcept {
    if (bytes.size() < 8) {
        return 0;
    }
    const auto  limit = bytes.size() - 7;
    std::size_t pos   = 0;
    unsigned    count = 0;
    while (pos < limit && count < anchors.size()) {
        /*
         * Test the two-byte selector before hashing. The final seven bytes
         * are reserved for the last legal unaligned 64-bit hash input.
         */
#if defined(STRATA_CPU_NEON)
        const auto select = [](const unsigned char* start) {
            const auto first = vceqq_u8(vld1q_u8(start), vdupq_n_u8(0xa5));
            return vbicq_u8(first, vtstq_u8(vld1q_u8(start + 1), vdupq_n_u8(3)));
        };
        while (limit - pos >= 64) {
            const auto* start = bytes.data() + pos;
            const auto  a     = vorrq_u8(select(start), select(start + 16));
            const auto  b     = vorrq_u8(select(start + 32), select(start + 48));
            const auto  hits  = vorrq_u8(a, b);
            const auto  mask  = vreinterpret_u64_u8(vorr_u8(vget_low_u8(hits), vget_high_u8(hits)));
            if (vget_lane_u64(mask, 0)) {
                break;
            }
            pos += 64;
        }
#elif defined(STRATA_CPU_SSE2)
        while (limit - pos >= 16) {
            const auto* start = bytes.data() + pos;
            const auto  first = _mm_loadu_si128(reinterpret_cast<const __m128i*>(start));
            const auto  next  = _mm_loadu_si128(reinterpret_cast<const __m128i*>(start + 1));
            const auto  a     = _mm_cmpeq_epi8(first, _mm_set1_epi8(static_cast<char>(0xa5)));
            const auto  b =
                _mm_cmpeq_epi8(_mm_and_si128(next, _mm_set1_epi8(3)), _mm_setzero_si128());
            const auto mask = static_cast<unsigned>(_mm_movemask_epi8(_mm_and_si128(a, b)));
            if (mask) {
                pos += std::countr_zero(mask);
                break;
            }
            pos += 16;
        }
#endif
        const auto* current =
            static_cast<const unsigned char*>(std::memchr(bytes.data() + pos, 0xa5, limit - pos));
        if (!current) {
            break;
        }
        pos = static_cast<std::size_t>(current - bytes.data());
        if (!(current[1] & 3)) {
            std::uint64_t word;
            std::memcpy(&word, current, sizeof(word));
            const auto hash  = (word ^ (word >> 32)) * 0x9e3779b185ebca87ULL;
            anchors[count++] = (hash & ~0xffffULL) | pos;
        }
        ++pos;
    }
    return count;
}

}
