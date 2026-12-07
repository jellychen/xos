/**
 * @file test-checked-math.cc
 * @brief Exercises Common's numerics contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/numerics/checked-math.h"

#include <cstdint>
#include <limits>

namespace XOS::Common::Tests {

/**
 * @brief Check integer overflow and narrowing against a wide oracle.
 */
void TestNumerics() {
    static_assert(XOS::Common::CheckedAdd(1u, 2u) == 3u);
    static_assert(!XOS::Common::CheckedAdd(std::numeric_limits<unsigned>::max(), 1u));
    static_assert(!XOS::Common::CheckedAdd(std::numeric_limits<int>::min(), -1));
    static_assert(!XOS::Common::CheckedSubtract(0u, 1u));
    static_assert(!XOS::Common::CheckedSubtract(0, std::numeric_limits<int>::min()));
    static_assert(!XOS::Common::CheckedCast<unsigned>(-1));
    static_assert(!XOS::Common::CheckedCast<std::uint8_t>(256));
    static_assert(
        !XOS::Common::CheckedMultiply(std::numeric_limits<std::int64_t>::min(), std::int64_t{-1}));
    static_assert(!XOS::Common::CheckedMultiply(std::numeric_limits<unsigned>::max(), 2u));
    static_assert(XOS::Common::CheckedMultiply(-3, -3) == 9);

    // Compare every narrow signed arithmetic result with a wider integer oracle.
    for (int left = -128; left < 128; ++left) {
        for (int right = -128; right < 128; ++right) {
            const auto first  = static_cast<std::int8_t>(left);
            const auto second = static_cast<std::int8_t>(right);
            CHECK(
                XOS::Common::CheckedAdd(first, second) ==
                XOS::Common::CheckedCast<std::int8_t>(left + right));
            CHECK(
                XOS::Common::CheckedSubtract(first, second) ==
                XOS::Common::CheckedCast<std::int8_t>(left - right));
            CHECK(
                XOS::Common::CheckedMultiply(first, second) ==
                XOS::Common::CheckedCast<std::int8_t>(left * right));
        }
    }
}

}  // namespace XOS::Common::Tests
