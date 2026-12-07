/**
 * @file test-random.cc
 * @brief Verifies reproducible MT19937 output, bounded distributions and system randomness.
 */

#include "../../../../common/random/random.h"
#include "../../../../common/diagnostics/check.h"

#include <algorithm>
#include <array>
#include <limits>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Verify published Python integer-seed behavior and validated state restoration.
 */
void CheckReproducibility() {
    XOS::Common::Random::Generator generator(42);
    CHECK(generator.Random() == 0.6394267984578837);
    CHECK(generator.Random() == 0.025010755222666936);
    CHECK(generator.GetRandBits(64).GetValue() == 4517457392071889495ULL);
    generator.Seed(-42);
    CHECK(generator.RandRange(10).GetValue() == 1);
    CHECK(generator.RandRange(10).GetValue() == 0);
    std::array<std::byte, 7> bytes;
    generator.RandBytes(bytes);
    constexpr std::array expected{
        std::byte{0xfb},
        std::byte{0x40},
        std::byte{0xd6},
        std::byte{0xbd},
        std::byte{0x52},
        std::byte{0x68},
        std::byte{0x46}};
    CHECK(bytes == expected);

    generator.Seed(42);
    std::array<std::byte, 13> wide;
    constexpr std::array      expectedWide{
        std::byte{0x9d},
        std::byte{0x79},
        std::byte{0xb1},
        std::byte{0xa3},
        std::byte{0x7f},
        std::byte{0x31},
        std::byte{0x80},
        std::byte{0x1c},
        std::byte{0xd1},
        std::byte{0x1a},
        std::byte{0x67},
        std::byte{0x06},
        std::byte{0x0b}};
    CHECK(!generator.GetRandBits(100, wide) && wide == expectedWide);
    CHECK(generator.GetRandBits(101, std::span(wide).first(12)) == std::errc::invalid_argument);
    generator.Seed(42);
    double later = 0;
    for (unsigned count = 0; count < 1000; ++count) {
        later = generator.Random();
    }
    CHECK(later == 0.8554501933059546);

    const auto gaussian = generator.Gauss();
    CHECK(gaussian);
    const auto state = generator.GetState();
    CHECK(state.gaussian_);
    const auto second = generator.Gauss().GetValue();
    CHECK(!generator.SetState(state) && generator.Gauss().GetValue() == second);
    CHECK(generator.SetState(XOS::Common::Random::State{}) == std::errc::invalid_argument);
    CHECK(!generator.GetRandBits(65) && generator.GetRandBits(0).GetValue() == 0);
    CHECK(!generator.RandRange(2, 2) && !generator.RandRange(1, 5, 0));
    CHECK(generator.RandInt(
        std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()));
}

/**
 * @brief Verify uniform samples, weights, counts and in-place permutation.
 */
void CheckSampling() {
    XOS::Common::Random::Generator generator(42);
    const auto                selected = generator.Sample(100, 8);
    CHECK(
        selected &&
        selected.GetValue() == (std::vector<std::size_t>{81, 14, 3, 94, 35, 31, 28, 17}));
    const std::array<std::size_t, 3> counts{2, 0, 1};
    const auto                       repeated = generator.Sample(3, 3, counts);
    CHECK(
        repeated && std::count(repeated.GetValue().begin(), repeated.GetValue().end(), 0) == 2);
    const std::array weights{0.0, 3.0, 0.0};
    const auto       weighted = generator.Choices(3, 12, weights);
    CHECK(
        weighted &&
        std::all_of(weighted.GetValue().begin(), weighted.GetValue().end(), [](auto index) {
            return index == 1;
        }));
    CHECK(!generator.Sample(3, 4) && !generator.Choices(0, 1));
    const std::array zero{0.0, 0.0, 0.0};
    CHECK(!generator.Choices(3, 1, zero));
    std::array values{1, 2, 3, 4, 5};
    CHECK(generator.Choice(std::span<const int>(values)));
    generator.Shuffle(std::span<int>(values));
    std::sort(values.begin(), values.end());
    CHECK(values == (std::array{1, 2, 3, 4, 5}));
}

/**
 * @brief Exercise each distribution and system random error propagation.
 */
void CheckDistributions() {
    XOS::Common::Random::Generator generator(234);
    for (unsigned count = 0; count < 64; ++count) {
        const auto beta       = generator.BetaVariate(2, 3);
        const auto binomial   = generator.BinomialVariate(27, 0.3);
        const auto angle      = generator.VonMisesVariate(-0.2, 3);
        const auto range      = generator.RandRange(9, -11, -4);
        const auto triangular = generator.Triangular(-2, 8, 2);
        CHECK(beta && beta.GetValue() >= 0 && beta.GetValue() <= 1);
        CHECK(binomial && binomial.GetValue() <= 27);
        CHECK(angle && angle.GetValue() >= 0 && angle.GetValue() < 6.284);
        CHECK(
            range && range.GetValue() <= 9 && range.GetValue() > -11 &&
            (9 - range.GetValue()) % 4 == 0);
        CHECK(triangular && triangular.GetValue() >= -2 && triangular.GetValue() <= 8);
        CHECK(generator.NormalVariate() && generator.GammaVariate(2, 1));
        CHECK(generator.ParetoVariate(2).GetValue() >= 1);
        CHECK(generator.WeibullVariate(2, 1).GetValue() >= 0);
        CHECK(generator.LogNormalVariate(0, 1).GetValue() > 0);
        CHECK(generator.ExpoVariate(0.7).GetValue() >= 0);
    }
    CHECK(
        !generator.ParetoVariate(0) && !generator.BinomialVariate(2, 1.1) &&
        !generator.ExpoVariate(0));
    const XOS::Common::Random::SystemRandom system;
    std::array<std::byte, 32>          seed;
    const auto                         error = system.RandBytes(seed);
    if (error == std::errc::operation_not_supported) {
        return;
    }
    CHECK(!error);
    CHECK(system.RandInt(4, 4).GetValue() == 4 && system.GetRandBits(0).GetValue() == 0);
    CHECK(system.RandRange(4, 5).GetValue() == 4 && system.Random().GetValue() < 1);
}

}  // namespace

/**
 * @brief Run pseudorandom engine, sampling and distribution regression groups.
 */
void TestRandom() {
    CheckReproducibility();
    CheckSampling();
    CheckDistributions();
}

}  // namespace XOS::Common::Tests
