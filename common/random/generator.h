/**
 * @file generator.h
 * @brief Exposes reproducible random numbers, sampling and probability distributions.
 */

#ifndef COMMON_RANDOM_GENERATOR_H
#define COMMON_RANDOM_GENERATOR_H

#include "state.h"
#include "../types/result.h"

#include <concepts>
#include <functional>
#include <span>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <vector>

namespace XOS::Common::Random {

/**
 * @brief Reports a random operation's value or invalid input condition.
 */
template <class T>
using SampleResult = Result<T, std::errc>;

/**
 * @brief Stateful MT19937 generator for simulation and deterministic sampling.
 * @details Use a generator per thread, or externally serialize shared calls. The generator
 *          is reproducible and must not be used for secure tokens or secrets.
 */
class Generator final {
public:

    /**
     * @brief Create a deterministic generator using the default seed.
     */
    Generator() noexcept;

    /**
     * @brief Create a generator with a fixed-width unsigned integer seed.
     * @param seed Reproducible starting value.
     */
    explicit Generator(std::uint64_t seed) noexcept;

    /**
     * @brief Create a generator using a signed seed's magnitude.
     * @tparam Int Signed integer type no wider than 64 bits.
     * @param seed Reproducible starting value.
     */
    template <std::signed_integral Int>
    explicit Generator(Int seed) noexcept {
        Seed(seed);
    }

    /**
     * @brief Reset the generator using a fixed-width integer.
     * @param seed Unsigned seed matching Python's MT19937 integer initialization.
     */
    void Seed(std::uint64_t seed) noexcept;

    /**
     * @brief Reset the generator using a signed integer's magnitude.
     * @tparam Int Signed integer type.
     * @param seed Signed value, including the minimum signed value.
     */
    template <std::signed_integral Int>
    void Seed(Int seed) noexcept {
        auto bits = static_cast<std::uint64_t>(seed);
        Seed(seed < 0 ? std::uint64_t{0} - bits : bits);
    }

    /**
     * @brief Reset using a sequence of least-significant-word-first integer seed words.
     * @param words Borrowed seed words, with trailing zero words ignored.
     */
    void Seed(std::span<const std::uint32_t> words) noexcept;

    /**
     * @brief Reset using a length-delimited byte seed.
     * @param bytes Borrowed bytes used in their entirety.
     * @details Byte seeds use Common's portable word encoding.
     */
    void Seed(std::span<const std::byte> bytes);

    /**
     * @brief Reset using the bytes of a string without making an input copy.
     * @param text Borrowed seed bytes.
     */
    void Seed(std::string_view text);

    /**
     * @brief Reset using system entropy.
     * @return Empty status or the platform entropy error.
     */
    [[nodiscard]] std::error_code SeedFromSystem() noexcept;

    /**
     * @brief Borrow the current state for copying or serialization.
     * @return State that changes on the next draw. Copy it to retain a snapshot.
     */
    [[nodiscard]] const State& GetState() const noexcept;

    /**
     * @brief Restore an independently stored state.
     * @param state Borrowed state snapshot.
     * @return Empty error code, or invalid_argument if the snapshot is invalid.
     */
    [[nodiscard]] std::error_code SetState(const State& state) noexcept;

    /**
     * @brief Draw one 53-bit uniform floating-point sample.
     * @return Value in the half-open interval [0, 1).
     */
    [[nodiscard]] double Random() noexcept;

    /**
     * @brief Generate a fixed-width unsigned value using the requested bits.
     * @param bits Number of bits from zero through 64.
     * @return Bit value or invalid_argument.
     */
    [[nodiscard]] SampleResult<std::uint64_t> GetRandBits(unsigned bits) noexcept;

    /**
     * @brief Generate a variable-width integer into caller-owned little-endian storage.
     * @param bits Requested number of random bits.
     * @param output Exact byte count rounded up from bits. Unused high bits are cleared.
     * @return Empty status or invalid_argument for a mismatched buffer size.
     */
    [[nodiscard]] std::error_code GetRandBits(
        std::size_t          bits,
        std::span<std::byte> output) noexcept;

    /**
     * @brief Generate bytes directly into a borrowed destination.
     * @param output Bytes to fill.
     */
    void RandBytes(std::span<std::byte> output) noexcept;

    /**
     * @brief Choose from the nonnegative integers below an endpoint.
     * @param stop Exclusive positive endpoint.
     * @return Chosen integer or invalid_argument.
     */
    [[nodiscard]] SampleResult<std::int64_t> RandRange(std::int64_t stop) noexcept;

    /**
     * @brief Choose a uniformly selected element of a signed range.
     * @param start First value of the range.
     * @param stop Exclusive endpoint.
     * @param step Nonzero signed increment.
     * @return Chosen integer or invalid_argument for an empty range.
     */
    [[nodiscard]] SampleResult<std::int64_t>
    RandRange(std::int64_t start, std::int64_t stop, std::int64_t step = 1) noexcept;

    /**
     * @brief Choose a uniformly selected integer between inclusive bounds.
     * @param low Lower bound.
     * @param high Upper bound.
     * @return Integer or invalid_argument if high precedes low.
     */
    [[nodiscard]] SampleResult<std::int64_t> RandInt(std::int64_t low, std::int64_t high) noexcept;

    /**
     * @brief Select one element without copying the population.
     * @tparam T Population element type.
     * @param population Nonempty borrowed sequence.
     * @return Borrowed element pointer or invalid_argument.
     */
    template <class T>
    [[nodiscard]] SampleResult<const T*> Choice(std::span<const T> population) noexcept {
        using Return = SampleResult<const T*>;
        if (population.empty()) {
            return Return::Failure(std::errc::invalid_argument);
        }
        return Return::Success(&population[Below(population.size())]);
    }

    /**
     * @brief Shuffle a mutable sequence in place.
     * @tparam T Swappable element type.
     * @param population Borrowed mutable sequence.
     */
    template <class T>
    void Shuffle(std::span<T> population) {
        for (auto count = population.size(); count > 1; --count) {
            using std::swap;
            swap(population[count - 1], population[Below(count)]);
        }
    }

    /**
     * @brief Choose indices uniformly or by weight with replacement.
     * @param populationSize Number of candidate items.
     * @param count Number of output indices.
     * @param weights Relative or cumulative weights, or empty for equal weights.
     * @param cumulative True when weights are already cumulative.
     * @return Ordered indices or an error for invalid weights or an empty population.
     */
    [[nodiscard]] SampleResult<std::vector<std::size_t>> Choices(
        std::size_t             populationSize,
        std::size_t             count      = 1,
        std::span<const double> weights    = {},
        bool                    cumulative = false);

    /**
     * @brief Choose indices without replacement, including multiplicities when supplied.
     * @param populationSize Number of independent entries.
     * @param count Number of indices required.
     * @param counts Optional multiplicities matching populationSize.
     * @return Indices in draw order or invalid_argument for an impossible sample.
     */
    [[nodiscard]] SampleResult<std::vector<std::size_t>>
    Sample(std::size_t populationSize, std::size_t count, std::span<const std::size_t> counts = {});

    /**
     * @brief Draw a sample between two bounds.
     * @param low First endpoint.
     * @param high Second endpoint.
     * @return Uniform sample.
     */
    [[nodiscard]] double Uniform(double low, double high) noexcept;

    /**
     * @brief Draw a triangularly distributed sample.
     * @param low Lower endpoint.
     * @param high Upper endpoint.
     * @param mode Optional peak, defaulting to the midpoint.
     * @return Sample or invalid_argument.
     */
    [[nodiscard]] SampleResult<double>
    Triangular(double low = 0, double high = 1, std::optional<double> mode = {}) noexcept;

    /**
     * @brief Draw an exponentially distributed signed sample.
     * @param rate Nonzero finite rate. Negative rates reflect the distribution.
     * @return Sample or a distribution error.
     */
    [[nodiscard]] SampleResult<double> ExpoVariate(double rate = 1) noexcept;

    /**
     * @brief Draw a Gaussian sample using a cached paired normal transform.
     * @param mean Distribution mean.
     * @param sigma Nonnegative standard deviation.
     * @return Sample or a distribution error.
     */
    [[nodiscard]] SampleResult<double> Gauss(double mean = 0, double sigma = 1) noexcept;

    /**
     * @brief Draw a normal sample without the paired Gaussian cache.
     * @param mean Distribution mean.
     * @param sigma Nonnegative standard deviation.
     * @return Sample or a distribution error.
     */
    [[nodiscard]] SampleResult<double> NormalVariate(double mean = 0, double sigma = 1) noexcept;

    /**
     * @brief Draw a log-normal sample.
     * @param mean Mean of the underlying normal distribution.
     * @param sigma Nonnegative deviation of the underlying normal distribution.
     * @return Sample or a distribution error.
     */
    [[nodiscard]] SampleResult<double> LogNormalVariate(double mean, double sigma) noexcept;

    /**
     * @brief Draw a gamma sample.
     * @param shape Positive shape parameter.
     * @param scale Positive scale parameter.
     * @return Sample, invalid_argument for an invalid parameter, or result_out_of_range
     *         if the shape exceeds the sampler's numeric range or the sample overflows.
     */
    [[nodiscard]] SampleResult<double> GammaVariate(double shape, double scale) noexcept;

    /**
     * @brief Draw a beta sample between zero and one.
     * @param alpha First positive shape.
     * @param beta Second positive shape.
     * @return Sample, invalid_argument for an invalid parameter, or result_out_of_range
     *         if either shape exceeds the underlying gamma sampler's numeric range.
     */
    [[nodiscard]] SampleResult<double> BetaVariate(double alpha, double beta) noexcept;

    /**
     * @brief Draw a positive Pareto sample.
     * @param alpha Positive shape parameter.
     * @return Sample or a distribution error.
     */
    [[nodiscard]] SampleResult<double> ParetoVariate(double alpha) noexcept;

    /**
     * @brief Draw a Weibull sample.
     * @param scale Positive scale.
     * @param shape Positive shape.
     * @return Sample or a distribution error.
     */
    [[nodiscard]] SampleResult<double> WeibullVariate(double scale, double shape) noexcept;

    /**
     * @brief Draw an angle with a von Mises distribution.
     * @param mean Mean direction in radians.
     * @param concentration Nonnegative concentration.
     * @return Angle in [0, 2 pi) or invalid_argument.
     */
    [[nodiscard]] SampleResult<double> VonMisesVariate(double mean, double concentration) noexcept;

    /**
     * @brief Draw the number of successes in independent Bernoulli trials.
     * @param trials Trial count.
     * @param probability Success probability between zero and one.
     * @return Sample, invalid_argument for an invalid probability, or result_out_of_range
     *         when a nondegenerate trial count exceeds 2^53.
     */
    [[nodiscard]] SampleResult<std::uint64_t> BinomialVariate(
        std::uint64_t trials      = 1,
        double        probability = 0.5) noexcept;

    /**
     * @brief Word emitted through the standard uniform bit generator interface.
     */
    using result_type = std::uint32_t;

    /**
     * @brief Minimum word value for standard random distributions.
     * @return Zero.
     */
    static constexpr result_type min() noexcept {
        return 0;
    }

    /**
     * @brief Maximum word value for standard random distributions.
     * @return Largest unsigned 32-bit value.
     */
    static constexpr result_type max() noexcept {
        return 0xffffffffU;
    }

    /**
     * @brief Draw a tempered 32-bit MT19937 word.
     * @return Next random word.
     */
    result_type operator()() noexcept;

private:

    /**
     * @brief Draw a uniformly selected unsigned index below a nonzero bound.
     * @param bound Exclusive endpoint.
     * @return Rejection-sampled integer.
     */
    [[nodiscard]] std::uint64_t Below(std::uint64_t bound) noexcept;

    /**
     * @brief Current MT19937 and Gaussian cache state.
     */
    State state_;
};

/**
 * @brief Obtain a default noncryptographic generator isolated to the calling thread.
 * @return Thread-local generator seeded once, using a time-based fallback without system entropy.
 */
[[nodiscard]] Generator& DefaultGenerator() noexcept;

}  // namespace XOS::Common::Random

#endif  // COMMON_RANDOM_GENERATOR_H
