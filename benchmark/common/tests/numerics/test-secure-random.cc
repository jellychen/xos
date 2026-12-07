/**
 * @file test-secure-random.cc
 * @brief Checks direct writes, bounds and concurrency for the system random source.
 */

#include "../../../../common/numerics/secure-random.h"
#include "../../../../common/diagnostics/check.h"

#include <algorithm>
#include <array>
#include <limits>
#include <thread>
#include <vector>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Check the destination size, including more bytes than one Linux kernel request.
 */
void CheckRandomBuffer() {
    constexpr std::byte    kSentinel{0x5a};
    constexpr std::size_t  kBytes = 512 * 1024 + 17;
    std::vector<std::byte> bytes(kBytes + 2, kSentinel);
    const auto             output = std::span(bytes).subspan(1, kBytes);
    CHECK(!FillRandomBytes(output));
    CHECK(bytes.front() == kSentinel && bytes.back() == kSentinel);
    const auto changed = [](auto byte) { return byte != kSentinel; };
    CHECK(std::any_of(output.begin(), output.begin() + 32, changed));
    CHECK(std::any_of(output.end() - 32, output.end(), changed));
}

/**
 * @brief Sample edge intervals and check every result fits its declared range.
 */
void CheckRandomRanges() {
    constexpr auto                         kMin = std::numeric_limits<std::int32_t>::min();
    constexpr auto                         kMax = std::numeric_limits<std::int32_t>::max();
    constexpr std::array<std::uint64_t, 6> kLimits{
        1,
        2,
        3,
        std::uint64_t{1} << 63,
        (std::uint64_t{1} << 63) + 1,
        std::numeric_limits<std::uint64_t>::max()};
    for (unsigned int iteration = 0; iteration < 128; ++iteration) {
        for (auto limit : kLimits) {
            const auto sample = RandomBelow(limit);
            CHECK(sample && sample.GetValue() < limit);
        }
        const auto full          = RandomIntInclusive(kMin, kMax);
        const auto narrow        = RandomIntInclusive(-4, -2);
        const auto fraction      = RandomDouble();
        const auto smallFraction = RandomFloat();
        CHECK(full && RandomBool());
        CHECK(narrow && narrow.GetValue() >= -4 && narrow.GetValue() <= -2);
        CHECK(fraction && fraction.GetValue() >= 0 && fraction.GetValue() < 1);
        CHECK(smallFraction && smallFraction.GetValue() >= 0 && smallFraction.GetValue() < 1);
    }
}

}  // namespace

/**
 * @brief Validate the empty, invalid, singleton, missing-source and supported cases.
 */
void TestSecureRandom() {
    CHECK(!FillRandomBytes({}));
    const auto invalid   = RandomBelow(0);
    const auto reversed  = RandomIntInclusive(3, -3);
    const auto singleton = RandomIntInclusive(
        std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::min());
    CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);
    CHECK(!reversed && reversed.GetError() == std::errc::invalid_argument);
    CHECK(singleton && singleton.GetValue() == std::numeric_limits<std::int32_t>::min());

    std::byte  byte;
    const auto error = FillRandomBytes(std::span(&byte, 1));
#if defined(_WIN32) || defined(__APPLE__) || defined(__linux__) || defined(__FreeBSD__) || \
    defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    CHECK(!error);
    std::thread other(CheckRandomRanges);
    CheckRandomBuffer();
    CheckRandomRanges();
    other.join();
#else
    CHECK(error == std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Common::Tests
