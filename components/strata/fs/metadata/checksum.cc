/**
 * @file checksum.cc
 * @brief Chained CRC32C for published roots, log frames, immutable pages and WAL data.
 */

#include "format.h"

#include "../cpu.h"

#include <array>
#include <cstring>

#if defined(STRATA_CPU_ARM_CRC)
#include <arm_acle.h>
#elif defined(STRATA_CPU_X86_CRC)
#include <nmmintrin.h>
#endif

namespace XOS::Strata::Detail::Metadata {

namespace {

constexpr auto kTable = [] {
    std::array<std::uint32_t, 256> table{};
    for (unsigned i = 0; i < table.size(); ++i) {
        auto value = i;
        for (int j = 0; j < 8; ++j) {
            value = (value >> 1) ^ ((value & 1) ? 0x82f63b78U : 0U);
        }
        table[i] = value;
    }
    return table;
}();

#if defined(STRATA_CPU_ARM_CRC) || defined(STRATA_CPU_X86_CRC)
constexpr unsigned kStride = 1024;

/*
 * A raw CRC is linear over GF(2). Tabulate advancement by one stripe of
 * zero bytes for each bit, then combine those columns into four byte tables.
 */
constexpr auto kAdvance = [] {
    std::array<std::array<std::uint32_t, 256>, 4> tables{};
    std::uint32_t                                 column = 1U << 31;
    for (unsigned i = 0; i < kStride; ++i) {
        column = kTable[column & 255] ^ (column >> 8);
    }
    for (int bit = 31; bit >= 0; --bit) {
        tables[bit / 8][1U << (bit % 8)] = column;
        column                           = (column >> 1) ^ ((column & 1) ? 0x82f63b78U : 0U);
    }
    for (auto& table : tables) {
        for (unsigned base = 2; base < 256; base *= 2) {
            for (unsigned i = 1; i < base; ++i) {
                table[base + i] = table[base] ^ table[i];
            }
        }
    }
    return tables;
}();

/**
 * @brief Append one independent stripe without scanning its bytes a second time.
 * @param crc Raw CRC state up to this stripe.
 * @param suffix Raw CRC of one stripe computed with initial state zero.
 * @return Combined raw CRC in the original byte order.
 */
inline std::uint32_t Combine(std::uint32_t crc, std::uint32_t suffix) noexcept {
    return suffix ^ kAdvance[0][crc & 255] ^ kAdvance[1][(crc >> 8) & 255] ^
           kAdvance[2][(crc >> 16) & 255] ^ kAdvance[3][crc >> 24];
}

/**
 * @brief Consume one unaligned little-endian word.
 * @param crc Uncomplemented running state.
 * @param bytes At least eight accessible bytes.
 * @return Updated raw CRC.
 */
#if defined(STRATA_CPU_X86_CRC) && (defined(__clang__) || defined(__GNUC__))
STRATA_TARGET_CPU("sse4.2,crc32")
#endif
inline std::uint32_t Word(std::uint32_t crc, const unsigned char* bytes) noexcept {
    std::uint64_t value;
    std::memcpy(&value, bytes, sizeof(value));
#if defined(STRATA_CPU_ARM_CRC) && defined(__aarch64__)
    return __crc32cd(crc, value);
#elif defined(STRATA_CPU_ARM_CRC)
    crc = __crc32cw(crc, static_cast<std::uint32_t>(value));
    return __crc32cw(crc, static_cast<std::uint32_t>(value >> 32));
#elif defined(__x86_64__) || defined(_M_X64)
    return static_cast<std::uint32_t>(_mm_crc32_u64(crc, value));
#else
    crc = _mm_crc32_u32(crc, static_cast<std::uint32_t>(value));
    return _mm_crc32_u32(crc, static_cast<std::uint32_t>(value >> 32));
#endif
}

/**
 * @brief Interleave four independent stripes to hide hardware CRC latency.
 * @param crc Uncomplemented initial state for the first stripe only.
 * @param bytes Borrowed bytes at any alignment.
 * @param size Number of valid bytes.
 * @return Raw state after all full stripes and the exact remaining tail.
 */
#ifdef STRATA_CPU_X86_CRC
STRATA_TARGET_CPU("sse4.2,crc32")
#endif
std::uint32_t Hardware(std::uint32_t crc, const unsigned char* bytes, unsigned size) noexcept {
    while (size >= 4 * kStride) {
        std::uint32_t b = 0, c = 0, d = 0;
        for (unsigned i = 0; i < kStride; i += 8) {
            crc = Word(crc, bytes + i);
            b   = Word(b, bytes + kStride + i);
            c   = Word(c, bytes + 2 * kStride + i);
            d   = Word(d, bytes + 3 * kStride + i);
        }
        crc = Combine(Combine(Combine(crc, b), c), d);
        bytes += 4 * kStride;
        size -= 4 * kStride;
    }

    while (size >= 8) {
        crc = Word(crc, bytes);
        bytes += 8;
        size -= 8;
    }
    while (size--) {
#ifdef STRATA_CPU_ARM_CRC
        crc = __crc32cb(crc, *bytes++);
#else
        crc = _mm_crc32_u8(crc, *bytes++);
#endif
    }
    return crc;
}
#endif

}

/**
 * @brief Compute chained CRC32C without changing the stored polynomial or finalization.
 * @param previous Finalized checksum of preceding blocks, zero at a checkpoint.
 * @param bytes Borrowed bytes.
 * @param size Range length in bytes.
 * @return Finalized CRC32C.
 */
std::uint32_t Checksum(std::uint32_t previous, const unsigned char* bytes, unsigned size) noexcept {
#if defined(STRATA_CPU_ARM_CRC)
    return ~Hardware(~previous, bytes, size);
#else
#ifdef STRATA_CPU_X86_CRC
    if (UseX86Crc()) {
        return ~Hardware(~previous, bytes, size);
    }
#endif
    auto crc = ~previous;
    while (size--) {
        crc = kTable[(crc ^ *bytes++) & 255] ^ (crc >> 8);
    }
    return ~crc;
#endif
}

}
