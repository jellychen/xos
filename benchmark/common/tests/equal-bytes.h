/**
 * @file equal-bytes.h
 * @brief Compares byte sequences in Common test assertions.
 */

#ifndef BENCHMARK_COMMON_TESTS_EQUAL_BYTES_H
#define BENCHMARK_COMMON_TESTS_EQUAL_BYTES_H

#include <algorithm>
#include <cstdint>
#include <span>

namespace XOS::Common::Tests {

/**
 * @brief Compare the contents and lengths of two borrowed byte sequences.
 * @param actual Bytes read or produced by the operation under test.
 * @param expected Expected bytes for the assertion.
 * @return True when both sequences contain the same bytes in the same order.
 */
inline bool EqualBytes(std::span<const std::uint8_t> actual,
                       std::span<const std::uint8_t> expected) {
    return std::equal(actual.begin(), actual.end(), expected.begin(), expected.end());
}

}  // namespace XOS::Common::Tests

#endif  // BENCHMARK_COMMON_TESTS_EQUAL_BYTES_H
