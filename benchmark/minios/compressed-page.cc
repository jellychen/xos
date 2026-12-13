/**
 * @file compressed-page.cc
 * @brief Checks exact half-page capacity, dense fallback and arbitrary word positions.
 */

#include "kernel/compressed-page.h"

#include <cassert>
#include <cstdio>

int main() {
    using namespace XOS::MiniOS::Detail;
    constexpr size_t words = kPageSize / sizeof(uint64_t);
    CompressedPage   slot{};
    uint64_t         source[words], result[words];
    uint64_t         state = 43;
    for (size_t trial = 0; trial < 4096; ++trial) {
        const uint64_t fill = trial % 2 ? state : 0;
        for (auto& value : source) {
            value = fill;
        }
        const size_t count = trial % (words + 1);
        for (size_t i = 0; i < count; ++i) {
            state                             = state * 6364136223846793005ull + 1;
            source[(trial + 173 * i) % words] = fill ^ (state | 1);
        }
        const size_t bytes = slot.Encode(source);
        assert(bytes == (count <= 247 ? (9 + count) * sizeof(uint64_t) : 0));
        if (bytes) {
            CompressedPage stored;
            __builtin_memset(&stored, 0xa5, sizeof(stored));
            __builtin_memcpy(&stored, &slot, bytes);
            assert(stored.EncodedSize() == bytes);
            stored.Decode(result);
            for (size_t i = 0; i < words; ++i) {
                assert(source[i] == result[i]);
            }
        }
    }
    std::puts("Compressed pages: 4096 round trips and dense fallback checks: PASS");
}
