/**
 * @file acceleration.cc
 * @brief Differential checks for bounded page operations and persistent CRC32C.
 */

#include "../../components/strata/fs/byte-scan.h"
#include "../../components/strata/fs/cpu.h"
#include "../../components/strata/fs/metadata/format.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#if defined(STRATA_CPU_ARM_CRC) && defined(__aarch64__)
#include <arm_acle.h>
#endif

namespace {

using namespace XOS::Strata::Detail;

/**
 * @brief Keep optimized builds strict even when assertions are disabled.
 * @param result Required invariant.
 * @param line Source line of a failed invariant.
 */
void Check(bool result, int line) {
    if (!result) {
        std::fprintf(stderr, "Acceleration mismatch at line %d\n", line);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

#ifndef STRATA_NO_METADATA
/**
 * @brief Apply the Castagnoli polynomial bit by bit, independently of the engine.
 * @param seed Already finalized CRC.
 * @param bytes Arbitrarily aligned input.
 * @return Finalized reference value.
 */
std::uint32_t Reference(std::uint32_t seed, ByteView bytes) {
    auto value = ~seed;
    for (auto byte : bytes) {
        value ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ (value & 1 ? 0x82f63b78U : 0U);
        }
    }
    return ~value;
}

/**
 * @brief Cover empty chains, arbitrary seeds, split points and stripe boundaries.
 * @param input Randomized bytes with alignment slack.
 */
void CheckCrc(ByteView input) {
    using Metadata::Checksum;
    STRATA_CHECK(
        Checksum(0, reinterpret_cast<const unsigned char*>("123456789"), 9) == 0xe3069283U);
    STRATA_CHECK(Checksum(0x12345678U, nullptr, 0) == 0x12345678U);
    for (unsigned length :
         {0U,
          1U,
          7U,
          8U,
          15U,
          31U,
          63U,
          1023U,
          1024U,
          4095U,
          4096U,
          4097U,
          8191U,
          8192U,
          8195U,
          32768U,
          65535U,
          65536U}) {
        for (unsigned offset = 0; offset < 32; ++offset) {
            const auto range = input.subspan(offset, length);
            const auto seed  = 0x9e3779b1U * (length + offset);
            const auto crc   = Reference(seed, range);
            STRATA_CHECK(Checksum(seed, range.data(), length) == crc);
            const unsigned split = length * (offset + 1) / 32;
            const auto     first = Checksum(seed, range.data(), split);
            STRATA_CHECK(Checksum(first, range.data() + split, length - split) == crc);
        }
    }
}
#endif

#ifndef STRATA_NO_COMPRESSION
/**
 * @brief Reproduce the original sampling rule with one scalar histogram.
 * @param bytes Arbitrarily aligned page or prefix.
 * @return Expected compression decision.
 */
bool Compress(ByteView bytes) {
    if (bytes.size() < 32) {
        return false;
    }
    std::array<int, 256> counts{};
    if (bytes.size() < 4096) {
        std::size_t pairs = 0;
        for (auto value : bytes) {
            pairs += counts[value]++;
        }
        return pairs > bytes.size() * (bytes.size() - 1) / 512 + bytes.size() / 4;
    }
    for (unsigned window = 0; window < 4; ++window) {
        for (auto value : bytes.subspan(window * (bytes.size() - 512) / 3, 512)) {
            ++counts[value];
        }
    }
    int score = 0;
    for (int count : counts) {
        score += (count - 8) * (count - 8);
    }
    return score > 3200;
}
#endif

/**
 * @brief Compare candidate selection and complete hashes against a bytewise walk.
 * @param bytes Arbitrary source range.
 */
void CheckPage(ByteView bytes) {
#ifndef STRATA_NO_COMPRESSION
    STRATA_CHECK(TryCompression(bytes) == Compress(bytes));
#endif
    std::array<std::uint64_t, 96> anchors{};
    const auto                    count = ContentAnchors(bytes, anchors);
    unsigned                      found = 0;
    for (std::size_t i = 0; i + 8 <= bytes.size() && found < anchors.size(); ++i) {
        if (bytes[i] == 0xa5 && !(bytes[i + 1] & 3)) {
            std::uint64_t word;
            std::memcpy(&word, bytes.data() + i, 8);
            const auto hash = (word ^ (word >> 32)) * 0x9e3779b185ebca87ULL;
            STRATA_CHECK(anchors[found++] == ((hash & ~0xffffULL) | i));
        }
    }
    STRATA_CHECK(count == found);
}

/**
 * @brief Test both directions and every mismatch position through two wide vectors.
 * @param input Randomized source with room for all offsets.
 */
void CheckScans(ByteView input) {
    STRATA_CHECK(StoredPrefix({}) == 0);
    for (unsigned offset = 0; offset < 64; ++offset) {
        for (unsigned length = 0; length <= 97; ++length) {
            const auto range = input.subspan(offset, length);
            CheckPage(range);
            Bytes       copy(length + 65);
            auto*       b = copy.data() + 63 - offset;
            const auto* a = range.data();
            std::copy(range.begin(), range.end(), b);
            STRATA_CHECK(CommonPrefix(a, b, length) == length);
            STRATA_CHECK(CommonSuffix(a + length, b + length, length) == length);
            for (unsigned i = 0; i < length; ++i) {
                b[i] ^= 0x80;
                STRATA_CHECK(CommonPrefix(a, b, length) == i);
                STRATA_CHECK(CommonSuffix(a + length, b + length, length) == length - 1 - i);
                b[i] ^= 0x80;
            }

            std::fill_n(b, length, 0);
            STRATA_CHECK(StoredPrefix({b, length}) == 0);
            for (unsigned i = 0; i < length; ++i) {
                b[i] = 1;
                STRATA_CHECK(StoredPrefix({b, length}) == i + 1);
                b[i] = 0;
            }
        }
    }
}

/**
 * @brief Time repeated calls while preserving an observable output.
 * @tparam Function Callable that consumes one input range.
 * @param name Operation under test.
 * @param size Bytes per range.
 * @param function Returns a checksum, count or decision.
 */
template <class Function>
void Measure(const char* name, std::size_t size, Function function) {
    constexpr unsigned kIterations = 16384;
    std::uint64_t      result      = 0;
    const auto         start       = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < kIterations; ++i) {
        result += function(i % 32);
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    std::printf(
        "%s,%zu,%u,%.3f,%llu\n",
        name,
        size,
        kIterations,
        elapsed.count() * 1e9 / kIterations,
        static_cast<unsigned long long>(result));
}

/**
 * @brief Time the previous hardware CRC chain and single histogram on the same input.
 * @param input Randomized bytes with alignment slack.
 */
void Baseline(ByteView input) {
    std::puts("operation,bytes,iterations,ns_per_call,result");
    for (unsigned n : {4096U, 65536U}) {
#if defined(STRATA_CPU_ARM_CRC) && defined(__aarch64__) && !defined(STRATA_NO_METADATA)
        Measure("crc32c", n, [&](unsigned i) {
            std::uint32_t value = ~i;
            for (unsigned j = 0; j < n; j += 8) {
                std::uint64_t word;
                std::memcpy(&word, input.data() + i + j, sizeof(word));
                value = __crc32cd(value, word);
            }
            return ~value;
        });
#endif
#ifndef STRATA_NO_COMPRESSION
        Bytes zeros(n + 32);
        Measure("sample", n, [&](unsigned i) { return Compress(input.subspan(i, n)); });
        Measure("uniform", n, [&](unsigned i) { return Compress({zeros.data() + i, n}); });
#endif
    }
}

/**
 * @brief Measure cache-resident operations independently from host I/O.
 * @param input Randomized bytes with alignment slack.
 */
void Time(ByteView input) {
    std::puts("operation,bytes,iterations,ns_per_call,result");
    Bytes copy(input.begin(), input.end());
    for (unsigned n : {4096U, 65536U}) {
#ifndef STRATA_NO_METADATA
        Measure(
            "crc32c", n, [&](unsigned i) { return Metadata::Checksum(i, input.data() + i, n); });
#endif
        std::array<std::uint64_t, 96> anchors{};
        Measure(
            "anchors", n, [&](unsigned i) { return ContentAnchors(input.subspan(i, n), anchors); });
        Measure("equal", n, [&](unsigned i) {
            return CommonPrefix(input.data() + i, copy.data() + i, n);
        });
        Bytes zeros(n + 32);
        Measure("sparse", n, [&](unsigned i) { return StoredPrefix({zeros.data() + i, n}); });
#ifndef STRATA_NO_COMPRESSION
        Measure("sample", n, [&](unsigned i) { return TryCompression(input.subspan(i, n)); });
        Measure("uniform", n, [&](unsigned i) { return TryCompression({zeros.data() + i, n}); });
#endif
    }
}

}

/**
 * @brief Compare every enabled operation with independent reference results.
 * @param argc Argument count.
 * @param argv Optional --time or --baseline requests a CPU-only measurement.
 * @return Zero after every check has passed.
 */
int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    STRATA_CHECK(argc == 1 || mode == "--time" || mode == "--baseline");
    std::mt19937 random(173355);
    Bytes        data(65536 + 64);
    for (auto& value : data) {
        value = static_cast<unsigned char>(random());
    }
    CheckScans(data);
#ifndef STRATA_NO_METADATA
    CheckCrc(data);
#endif
    for (unsigned n : {511U, 1024U, 4095U, 4096U, 4097U, 16384U, 32768U, 65536U}) {
        Bytes pattern(n);
        CheckPage(pattern);
        for (unsigned i = 0; i < n; i += 2) {
            pattern[i] = 0xa5;
        }
        CheckPage(pattern);
        for (unsigned run : {63U, 64U, 65U, 66U}) {
            for (unsigned i = 0; i < n; ++i) {
                pattern[i] = static_cast<unsigned char>(i);
            }
            std::fill_n(pattern.begin(), run, 12);
            CheckPage(pattern);
        }
        for (unsigned i = 0; i < 64; ++i) {
            CheckPage(ByteView(data).subspan(i, n));
            std::copy_n(data.begin(), n, pattern.begin());
            std::fill_n(pattern.begin(), i, 0xa5);
            pattern[n - 8] = 0xa5;
            pattern[n - 7] = 0;
            CheckPage(pattern);
        }
    }
    const char* scan = "portable";
#ifdef STRATA_CPU_NEON
    scan = "neon";
#elif defined(STRATA_CPU_SSE2)
    scan = "sse2";
#endif
#ifdef STRATA_CPU_AVX2
    if (UseAvx2()) {
        scan = "avx2";
    }
#endif
    const char* crc = "portable";
#if defined(STRATA_NO_METADATA)
    crc = "disabled";
#elif defined(STRATA_CPU_ARM_CRC)
    crc = "arm-crc";
#elif defined(STRATA_CPU_X86_CRC)
    if (UseX86Crc()) {
        crc = "sse4.2";
    }
#endif
    std::fprintf(stderr, "differential=pass scan=%s crc32c=%s\n", scan, crc);
    if (mode == "--baseline") {
        Baseline(data);
    } else if (mode == "--time") {
        Time(data);
    }
}
