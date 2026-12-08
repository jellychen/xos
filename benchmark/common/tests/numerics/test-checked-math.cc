/**
 * @file test-checked-math.cc
 * @brief Exercises Common's numerics contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/numerics/checked-math.h"

#include <array>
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

    // These operands exercise the signed and unsigned native-width overloads at runtime.
    constexpr std::array signedCases{
        std::numeric_limits<std::int32_t>::min(),
        -2,
        -1,
        0,
        1,
        2,
        std::numeric_limits<std::int32_t>::max()};
    for (const auto left : signedCases) {
        for (const auto right : signedCases) {
            const auto wide = static_cast<std::int64_t>(left);
            CHECK(CheckedAdd(left, right) == CheckedCast<std::int32_t>(wide + right));
            CHECK(CheckedSubtract(left, right) == CheckedCast<std::int32_t>(wide - right));
            CHECK(CheckedMultiply(left, right) == CheckedCast<std::int32_t>(wide * right));
        }
        const auto wide = static_cast<std::int64_t>(left);
        CHECK(CheckedCast<std::uint32_t>(left) == CheckedCast<std::uint32_t>(wide));
        CHECK(CheckedCast<std::uint8_t>(left) == CheckedCast<std::uint8_t>(wide));
    }
    constexpr std::array unsignedCases{0U, 1U, 2U, 65536U, std::uint32_t{0xffffffff}};
    for (const std::uint32_t left : unsignedCases) {
        for (const std::uint32_t right : unsignedCases) {
            const auto wide = static_cast<std::uint64_t>(left);
            CHECK(CheckedAdd(left, right) == CheckedCast<std::uint32_t>(wide + right));
            CHECK(CheckedMultiply(left, right) == CheckedCast<std::uint32_t>(wide * right));
            const auto difference = static_cast<std::int64_t>(left) - right;
            CHECK(CheckedSubtract(left, right) == CheckedCast<std::uint32_t>(difference));
        }
    }
}

}  // namespace XOS::Common::Tests
