/**
 * @file string-oracle.cc
 * @brief Independent byte-by-byte oracle for the native two-way search.
 */

#include "user/include/string.h"

#include <stdint.h>

namespace {

/**
 * @brief Compares the optimized first match against an exhaustive scan.
 * @param input Bytes to search.
 * @param size Input size in bytes.
 * @param pattern Pattern bytes, possibly containing zeros.
 * @param length Pattern size in bytes.
 * @return True when both searches agree on the first offset or absence.
 */
bool Check(
    const unsigned char* input,
    size_t               size,
    const unsigned char* pattern,
    size_t               length) noexcept {
    const void* expected = nullptr;
    for (size_t i = 0; i <= size && length <= size - i; ++i) {
        size_t j = 0;
        while (j < length && input[i + j] == pattern[j]) {
            ++j;
        }
        if (j == length) {
            expected = input + i;
            break;
        }
    }
    return memmem(input, size, pattern, length) == expected;
}

/**
 * @brief Decodes all binary strings of a fixed width without a terminator.
 * @param bytes Output array.
 * @param width Number of bytes to produce.
 * @param bits Enumerated bit pattern.
 */
void Decode(unsigned char* bytes, unsigned width, unsigned bits) noexcept {
    for (unsigned i = 0; i < width; ++i) {
        bytes[i] = (bits >> i) & 1;
    }
}

/**
 * @brief Advances a reproducible sequence of unsigned samples.
 * @return Pseudorandom word for test data generation.
 */
uint32_t Next() noexcept {
    static uint32_t state = 0x719aa531;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

}  // namespace

/**
 * @brief Exercises short binary strings, periodic inputs and random embedded matches.
 * @return Zero on agreement or a nonzero failure stage.
 */
extern "C" int main() {
    unsigned char input[512]{};
    unsigned char pattern[128]{};
    for (unsigned size = 0; size <= 10; ++size) {
        for (unsigned bits = 0; bits < (1U << size); ++bits) {
            Decode(input, size, bits);
            for (unsigned length = 0; length <= 7; ++length) {
                for (unsigned value = 0; value < (1U << length); ++value) {
                    Decode(pattern, length, value);
                    if (!Check(input, size, pattern, length)) {
                        return 1;
                    }
                }
            }
        }
    }

    /*
     * Small alphabets produce long partial matches and repeated suffixes.
     * Injecting a complete pattern stresses positions after earlier mismatches.
     */
    for (unsigned round = 0; round < 100000; ++round) {
        const size_t   size     = Next() % sizeof(input);
        const size_t   length   = Next() % sizeof(pattern);
        const unsigned alphabet = 1U << (1 + Next() % 8);
        for (size_t i = 0; i < size; ++i) {
            input[i] = Next() % alphabet;
        }
        for (size_t i = 0; i < length; ++i) {
            pattern[i] = Next() % alphabet;
        }
        if (round % 2 && size >= length) {
            const size_t offset = Next() % (size - length + 1);
            for (size_t i = 0; i < length; ++i) {
                input[offset + i] = pattern[i];
            }
        }
        if (!Check(input, size, pattern, length)) {
            return 2;
        }
    }
    return 0;
}
