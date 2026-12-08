/**
 * @file test-random.cc
 * @brief Verifies reproducible MT19937 output, bounded distributions and system randomness.
 */

#include "../../../../common/random/random.h"
#include "../../../../common/diagnostics/check.h"

#include <algorithm>
#include <array>
#include <cmath>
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
    auto unusable           = XOS::Common::Random::State{};
    unusable.words_.front() = 1;
    const auto original     = generator.GetState();
    CHECK(generator.SetState(unusable) == std::errc::invalid_argument);
    CHECK(
        generator.GetState().index_ == original.index_ &&
        generator.GetState().words_ == original.words_ &&
        generator.GetState().gaussian_ == original.gaussian_);
    unusable.words_.front() = 0x80000000U;
    XOS::Common::Random::Generator boundary;
    CHECK(!boundary.SetState(unusable));
    CHECK(boundary() != 0);
    CHECK(!generator.GetRandBits(65) && generator.GetRandBits(0).GetValue() == 0);
    CHECK(!generator.RandRange(2, 2) && !generator.RandRange(1, 5, 0));
    CHECK(generator.RandRange(1, 5, -1).GetError() == std::errc::invalid_argument);
    CHECK(generator.RandInt(5, 4).GetError() == std::errc::invalid_argument);
    CHECK(generator.RandInt(
        std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()));
}

/**
 * @brief Verify uniform samples, weights, counts and in-place permutation.
 */
void CheckSampling() {
    XOS::Common::Random::Generator generator(42);
    const auto                     selected = generator.Sample(100, 8);
    CHECK(
        selected &&
        selected.GetValue() == (std::vector<std::size_t>{81, 14, 3, 94, 35, 31, 28, 17}));
    const std::array<std::size_t, 3> counts{2, 0, 1};
    const auto                       repeated = generator.Sample(3, 3, counts);
    CHECK(repeated && std::count(repeated.GetValue().begin(), repeated.GetValue().end(), 0) == 2);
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
    const auto uniform = generator.Choices(1, 3);
    CHECK(uniform && uniform.GetValue() == (std::vector<std::size_t>{0, 0, 0}));
    const std::array cumulative{0.0, 3.0, 3.0};
    const auto       cumulativeSample = generator.Choices(3, 3, cumulative, true);
    CHECK(cumulativeSample && cumulativeSample.GetValue() == (std::vector<std::size_t>{1, 1, 1}));
    CHECK(!generator.Choices(3, 1, std::array{1.0, 0.0, 3.0}, true));
    CHECK(!generator.Choices(3, 1, std::array{1.0, -1.0, 3.0}));
    CHECK(generator.Choices(3, 1, std::array{1.0}).GetError() == std::errc::invalid_argument);
    constexpr auto kMaxWeight = std::numeric_limits<double>::max();
    CHECK(
        generator.Choices(2, 1, std::array{kMaxWeight, kMaxWeight}).GetError() ==
        std::errc::invalid_argument);
    const auto beforeChoices = generator.GetState();
    const auto empty         = generator.Choices(0, 0);
    const auto emptyWeighted = generator.Choices(3, 0, cumulative, true);
    CHECK(empty && empty.GetValue().empty());
    CHECK(emptyWeighted && emptyWeighted.GetValue().empty());
    CHECK(generator.Choices(3, 0, zero).GetError() == std::errc::invalid_argument);
    const auto drawn = generator.Choices(8, 32);
    CHECK(drawn && !generator.SetState(beforeChoices));
    for (const auto index : drawn.GetValue()) {
        CHECK(index == static_cast<std::size_t>(generator.Random() * 8));
    }
    constexpr auto kPopulationLimit = std::numeric_limits<std::size_t>::max();
    const auto     bounded          = generator.Choices(kPopulationLimit, 32);
    CHECK(bounded);
    for (const auto index : bounded.GetValue()) {
        CHECK(index < kPopulationLimit);
    }
    const std::array<std::size_t, 1> wrongCount{3};
    CHECK(generator.Sample(3, 1, wrongCount).GetError() == std::errc::invalid_argument);
    const std::array overflowingCounts{std::numeric_limits<std::size_t>::max(), std::size_t{1}};
    CHECK(generator.Sample(2, 1, overflowingCounts).GetError() == std::errc::value_too_large);
    std::array values{1, 2, 3, 4, 5};
    CHECK(generator.Choice(std::span<const int>{}).GetError() == std::errc::invalid_argument);
    CHECK(generator.Choice(std::span<const int>(values)));
    generator.Shuffle(std::span<int>(values));
    std::sort(values.begin(), values.end());
    CHECK(values == (std::array{1, 2, 3, 4, 5}));
}

/**
 * @brief Exercise large trial counts and check that the samples retain binomial variance.
 */
void CheckLargeBinomial() {
    using XOS::Common::Random::Generator;
    Generator          generator(234);
    constexpr unsigned kSamples       = 128;
    constexpr auto     kMaximumTrials = std::uint64_t{1} << 53;
    for (const auto trials : {std::uint64_t{8192}, kMaximumTrials}) {
        for (const double probability : {0.0625, 0.5, 0.9375}) {
            const auto mean      = static_cast<double>(trials) * probability;
            const auto deviation = std::sqrt(mean * (1 - probability));
            double     sum       = 0;
            double     squares   = 0;
            for (unsigned sample = 0; sample < kSamples; ++sample) {
                const auto drawn = generator.BinomialVariate(trials, probability);
                CHECK(drawn && drawn.GetValue() <= trials);
                const auto offset = (static_cast<double>(drawn.GetValue()) - mean) / deviation;
                sum += offset;
                squares += offset * offset;
            }
            CHECK(std::abs(sum / kSamples) < 0.5);
            CHECK(squares / kSamples > 0.3 && squares / kSamples < 2.0);
        }
    }

    // One expected success at the largest supported trial count.
    constexpr double kRare = 0x1.0p-53;
    Generator        reflected(55);
    generator.Seed(55);
    std::uint64_t total = 0;
    for (unsigned sample = 0; sample < kSamples; ++sample) {
        const auto sparse = generator.BinomialVariate(kMaximumTrials, kRare);
        const auto dense  = reflected.BinomialVariate(kMaximumTrials, 1 - kRare);
        CHECK(
            sparse && sparse.GetValue() < 20 && dense &&
            dense.GetValue() == kMaximumTrials - sparse.GetValue());
        total += sparse.GetValue();
    }
    CHECK(total > kSamples / 2 && total < 2 * kSamples);
    const auto outOfRange = generator.BinomialVariate(kMaximumTrials + 1, 0.5);
    CHECK(!outOfRange && outOfRange.GetError() == std::errc::result_out_of_range);
}

/**
 * @brief Check that a highly concentrated circular sample can still vary around its mean.
 */
void CheckConcentratedAngles() {
    XOS::Common::Random::Generator generator(31);
    constexpr double               kMean          = 1.25;
    constexpr double               kConcentration = 1e18;
    constexpr unsigned             kSamples       = 128;
    double                         sum            = 0;
    double                         squares        = 0;
    for (unsigned sample = 0; sample < kSamples; ++sample) {
        const auto angle = generator.VonMisesVariate(kMean, kConcentration);
        CHECK(angle);
        const auto offset = (angle.GetValue() - kMean) * std::sqrt(kConcentration);
        sum += offset;
        squares += offset * offset;
    }
    CHECK(std::abs(sum / kSamples) < 0.5);
    CHECK(squares / kSamples > 0.3 && squares / kSamples < 2.0);
}

/**
 * @brief Reject shapes that overflow gamma rejection arithmetic without consuming a draw.
 */
void CheckGammaNumericRange() {
    using XOS::Common::Random::Generator;
    constexpr auto kShape = std::numeric_limits<double>::max();
    Generator      generator(234);
    const auto     gamma = generator.GammaVariate(kShape, 1);
    const auto     left  = generator.BetaVariate(kShape, 2);
    const auto     right = generator.BetaVariate(2, kShape);
    CHECK(!gamma && gamma.GetError() == std::errc::result_out_of_range);
    CHECK(!left && left.GetError() == std::errc::result_out_of_range);
    CHECK(!right && right.GetError() == std::errc::result_out_of_range);
    CHECK(generator.Random() == Generator(234).Random());

    const auto scaled = generator.GammaVariate(1e100, 1e-100);
    CHECK(scaled && std::abs(scaled.GetValue() - 1.0) < 1e-12);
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
    CHECK(generator.Uniform(3, 3) == 3);
    const auto uniform = generator.Uniform(9, -5);
    CHECK(uniform >= -5 && uniform <= 9);
}

/**
 * @brief Verify degenerate distributions, rejected domains and finite-result constraints.
 */
void CheckDistributionBoundaries() {
    using XOS::Common::Random::Generator;
    constexpr auto kInfinity = std::numeric_limits<double>::infinity();
    constexpr auto kNaN      = std::numeric_limits<double>::quiet_NaN();
    constexpr auto kLargest  = std::numeric_limits<double>::max();
    Generator      generator(42);

    CHECK(generator.Triangular(4, 4).GetValue() == 4);
    const auto extremePeak = generator.Triangular(-kLargest, kLargest, 0);
    CHECK(extremePeak && std::isfinite(extremePeak.GetValue()));
    const auto defaultPeak = generator.Triangular(1, 2);
    CHECK(defaultPeak && defaultPeak.GetValue() >= 1 && defaultPeak.GetValue() <= 2);
    CHECK(generator.ExpoVariate(-0.5).GetValue() < 0);
    CHECK(generator.Gauss(5, 0).GetValue() == 5);
    CHECK(generator.NormalVariate(-3, 0).GetValue() == -3);
    const auto exponentialOverflow = generator.LogNormalVariate(kLargest, 0);
    CHECK(!exponentialOverflow && exponentialOverflow.GetError() == std::errc::result_out_of_range);

    // Invalid inputs must leave the next successful pseudorandom draw unchanged.
    const auto state = generator.GetState();
    CHECK(!generator.Triangular(kInfinity, 2));
    CHECK(!generator.Triangular(1, kInfinity));
    CHECK(!generator.Triangular(1, 2, kNaN));
    CHECK(!generator.Triangular(1, 2, 0) && !generator.Triangular(1, 2, 3));
    CHECK(!generator.ExpoVariate(kInfinity));
    CHECK(!generator.Gauss(kNaN, 1) && !generator.Gauss(0, -1));
    CHECK(!generator.NormalVariate(0, kInfinity));
    CHECK(!generator.LogNormalVariate(0, -1));
    CHECK(!generator.GammaVariate(0, 1) && !generator.GammaVariate(1, -1));
    CHECK(!generator.BetaVariate(-1, 1) && !generator.BetaVariate(1, kNaN));
    CHECK(!generator.ParetoVariate(kNaN));
    CHECK(!generator.WeibullVariate(0, 1) && !generator.WeibullVariate(1, 0));
    CHECK(!generator.VonMisesVariate(kInfinity, 1) && !generator.VonMisesVariate(0, -1));
    Generator restored;
    CHECK(!restored.SetState(state) && generator.Random() == restored.Random());

    CHECK(generator.BinomialVariate(0, 0.5).GetValue() == 0);
    CHECK(generator.BinomialVariate(5, 0).GetValue() == 0);
    CHECK(generator.BinomialVariate(5, 1).GetValue() == 5);
    const auto angle = generator.VonMisesVariate(7, 0);
    CHECK(angle && angle.GetValue() >= 0 && angle.GetValue() < 6.284);
}

/**
 * @brief Verify seed byte handling and bounds without relying on particular OS entropy bytes.
 */
void CheckSeedAndEntropy() {
    using namespace XOS::Common::Random;
    Generator              text;
    Generator              bytes;
    const std::string_view input("a\0b", 3);
    text.Seed(input);
    bytes.Seed(std::as_bytes(std::span(input.data(), input.size())));
    CHECK(text.GetRandBits(64).GetValue() == bytes.GetRandBits(64).GetValue());
    text.Seed(std::span<const std::uint32_t>{});
    bytes.Seed(std::uint64_t{0});
    CHECK(text.GetRandBits(64).GetValue() == bytes.GetRandBits(64).GetValue());
    CHECK(&DefaultGenerator() == &DefaultGenerator());

    const XOS::Common::Random::SystemRandom system;
    std::array<std::byte, 32>               seed;
    CHECK(!system.GetRandBits(0, {}));
    CHECK(system.GetRandBits(9, std::span(seed).first(1)) == std::errc::invalid_argument);
    CHECK(system.GetRandBits(65).GetError() == std::errc::invalid_argument);
    CHECK(system.RandInt(5, 4).GetError() == std::errc::invalid_argument);
    CHECK(system.RandRange(3, 5, 0).GetError() == std::errc::invalid_argument);
    CHECK(system.RandRange(0).GetError() == std::errc::invalid_argument);

    const auto error = system.RandBytes(seed);
    if (error == std::errc::operation_not_supported) {
        return;
    }
    CHECK(!error);
    CHECK(!bytes.SeedFromSystem());
    CHECK(!system.GetRandBits(13, std::span(seed).first(2)));
    CHECK((std::to_integer<unsigned>(seed[1]) & 0xe0) == 0);
    CHECK(system.RandInt(4, 4).GetValue() == 4 && system.GetRandBits(0).GetValue() == 0);
    CHECK(system.RandRange(4, 5).GetValue() == 4 && system.Random().GetValue() < 1);
    CHECK(system.RandRange(1).GetValue() == 0);
    CHECK(system.RandRange(4, 0, -4).GetValue() == 4);
    CHECK(system.RandInt(
        std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()));
}

}  // namespace

/**
 * @brief Run pseudorandom engine, sampling and distribution regression groups.
 */
void TestRandom() {
    CheckReproducibility();
    CheckSampling();
    CheckLargeBinomial();
    CheckConcentratedAngles();
    CheckGammaNumericRange();
    CheckDistributions();
    CheckDistributionBoundaries();
    CheckSeedAndEntropy();
}

}  // namespace XOS::Common::Tests
