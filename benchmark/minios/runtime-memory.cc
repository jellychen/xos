/**
 * @file runtime-memory.cc
 * @brief Exercises freestanding memory routines under test-only symbol names.
 */

#include <cassert>
#include <cstddef>
#include <cstdint>

/**
 * @brief Test alias for the kernel copy routine.
 * @param destination Nonoverlapping target.
 * @param source Source range.
 * @param size Number of bytes.
 * @return Destination.
 */
extern "C" void* MiniCopy(void* destination, const void* source, size_t size) noexcept;

/**
 * @brief Test alias for the kernel fill routine.
 * @param destination Target range.
 * @param value Value reduced to one byte.
 * @param size Number of bytes.
 * @return Destination.
 */
extern "C" void* MiniFill(void* destination, int value, size_t size) noexcept;

/**
 * @brief Checks every alignment pair and tail length, including guard bytes on each side.
 * @return Zero if all ranges matched.
 */
int main() {
    constexpr size_t                 width = sizeof(uintptr_t);
    alignas(uintptr_t) unsigned char input[24 * width]{};
    alignas(uintptr_t) unsigned char output[24 * width]{};
    for (size_t i = 0; i < sizeof(input); ++i) {
        input[i] = static_cast<unsigned char>(i + 1);
    }
    for (size_t from = 0; from < width; ++from) {
        for (size_t to = width; to < 2 * width; ++to) {
            for (size_t length = 0; length <= 21 * width; ++length) {
                assert(MiniFill(output, 0, sizeof(output)) == output);
                assert(MiniFill(output + to, 0x1ab, length) == output + to);
                for (size_t i = 0; i < sizeof(output); ++i) {
                    assert(output[i] == (i >= to && i < to + length ? 0xab : 0));
                }
                assert(MiniCopy(output + to, input + from, length) == output + to);
                for (size_t i = 0; i < sizeof(output); ++i) {
                    assert(output[i] == (i >= to && i < to + length ? input[from + i - to] : 0));
                }
            }
        }
    }
    return 0;
}
