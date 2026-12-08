/**
 * @file distributions.cc
 * @brief Implements continuous and discrete probability distributions.
 */

#include "generator.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <random>

namespace XOS::Common::Random {
namespace {

using Scalar         = SampleResult<double>;
constexpr auto kTurn = 2 * std::numbers::pi;

/**
 * @brief Leave headroom for the intermediate values in the standard gamma sampler.
 * @details libc++ divides 3 * shape by u * (1 - u). Its rejection loop cannot accept
 *          any candidate once that quotient overflows even near u = 0.5.
 */
constexpr double kMaxGammaShape = std::numeric_limits<double>::max() / 16;

/**
 * @brief Wrap a finite angle onto the positive unit circle.
 * @param angle Angle in radians.
 * @return Angle between zero and one turn.
 */
double Wrap(double angle) noexcept {
    const auto remainder = std::fmod(angle, kTurn);
    const auto positive  = remainder < 0 ? remainder + kTurn : remainder;
    return positive < kTurn ? positive : 0;
}

/**
 * @brief Validate an output that can overflow the requested numeric representation.
 * @param value Sample generated from validated parameters.
 * @return Finite sample or result_out_of_range.
 */
Scalar Finite(double value) noexcept {
    return std::isfinite(value) ? Scalar::Success(value)
                                : Scalar::Failure(std::errc::result_out_of_range);
}

/**
 * @brief Validate a positive floating-point parameter.
 * @param value Shape, scale or other strictly positive quantity.
 * @return True for a finite positive number.
 */
bool Positive(double value) noexcept {
    return std::isfinite(value) && value > 0;
}

/**
 * @brief Validate normal distribution parameters.
 * @param mean Distribution center.
 * @param sigma Standard deviation.
 * @return True for a finite center and nonnegative finite deviation.
 */
bool NormalParameters(double mean, double sigma) noexcept {
    return std::isfinite(mean) && std::isfinite(sigma) && sigma >= 0;
}

}  // namespace

/**
 * @brief Choose a uniform interpolation point between endpoints.
 * @param low First endpoint.
 * @param high Second endpoint.
 * @return Uniform interpolated value.
 */
double Generator::Uniform(double low, double high) noexcept {
    return std::lerp(low, high, Random());
}

/**
 * @brief Draw a sample using the inverse triangular distribution.
 * @param low Lower endpoint.
 * @param high Upper endpoint.
 * @param mode Peak, or midpoint when omitted.
 * @return Finite sample or invalid_argument.
 */
Scalar Generator::Triangular(double low, double high, std::optional<double> mode) noexcept {
    if (!std::isfinite(low) || !std::isfinite(high) ||
        (mode &&
         (!std::isfinite(*mode) || *mode < std::min(low, high) || *mode > std::max(low, high)))) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    auto uniform = Random();
    if (low == high) {
        return Scalar::Success(low);
    }
    const auto width = high - low;
    const auto peak  = mode ? (std::isfinite(width) ? (*mode - low) / width
                                                    : (*mode / 2 - low / 2) / (high / 2 - low / 2))
                            : 0.5;
    auto       cut   = peak;
    if (uniform > cut) {
        std::swap(low, high);
        uniform = 1 - uniform;
        cut     = 1 - cut;
    }
    return Scalar::Success(std::lerp(low, high, std::sqrt(uniform * cut)));
}

/**
 * @brief Generate an exponential distance or its reflection.
 * @param rate Signed nonzero rate.
 * @return Finite sample or invalid_argument.
 */
Scalar Generator::ExpoVariate(double rate) noexcept {
    if (!std::isfinite(rate) || rate == 0) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    return Finite(-std::log1p(-Random()) / rate);
}

/**
 * @brief Use the Box-Muller transform and retain the second value.
 * @param mean Distribution mean.
 * @param sigma Nonnegative standard deviation.
 * @return Finite Gaussian sample or an error.
 */
Scalar Generator::Gauss(double mean, double sigma) noexcept {
    if (!NormalParameters(mean, sigma)) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    if (state_.gaussian_) {
        const double saved = *state_.gaussian_;
        state_.gaussian_.reset();
        return Finite(mean + sigma * saved);
    }
    const auto angle  = Random() * kTurn;
    const auto radius = std::sqrt(-2 * std::log1p(-Random()));
    state_.gaussian_  = std::sin(angle) * radius;
    return Finite(mean + sigma * (std::cos(angle) * radius));
}

/**
 * @brief Draw a normal sample with the ratio-of-uniforms method.
 * @param mean Distribution mean.
 * @param sigma Nonnegative deviation.
 * @return Finite normal sample or an error.
 */
Scalar Generator::NormalVariate(double mean, double sigma) noexcept {
    if (!NormalParameters(mean, sigma)) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    // 4 exp(-1/2) / sqrt(2), the width of the enclosing sampling region.
    constexpr double kWidth = 1.7155277699214135;
    for (;;) {
        const auto u = Random() - 0.5;
        const auto v = 1 - Random();
        const auto z = kWidth * u / v;
        if (z * z <= -4 * std::log(v)) {
            return Finite(mean + sigma * z);
        }
    }
}

/**
 * @brief Exponentiate a normally distributed sample.
 * @param mean Underlying normal mean.
 * @param sigma Underlying normal standard deviation.
 * @return Finite log-normal sample or a distribution error.
 */
Scalar Generator::LogNormalVariate(double mean, double sigma) noexcept {
    const auto normal = NormalVariate(mean, sigma);
    return normal ? Finite(std::exp(normal.GetValue())) : normal;
}

/**
 * @brief Draw a gamma sample through the standard distribution implementation.
 * @param shape Finite positive shape.
 * @param scale Finite positive scale.
 * @return Finite gamma sample or an error.
 */
Scalar Generator::GammaVariate(double shape, double scale) noexcept {
    if (!Positive(shape) || !Positive(scale)) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    if (shape > kMaxGammaShape) {
        return Scalar::Failure(std::errc::result_out_of_range);
    }
    std::gamma_distribution<double> distribution(shape, 1);
    return Finite(distribution(*this) * scale);
}

/**
 * @brief Combine two gamma draws with a ratio that avoids overflow.
 * @param alpha First positive shape.
 * @param beta Second positive shape.
 * @return Sample in [0, 1] or an error.
 */
Scalar Generator::BetaVariate(double alpha, double beta) noexcept {
    if (!Positive(alpha) || !Positive(beta)) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    // Validate both shapes before drawing. A zero first draw can otherwise bypass the second.
    if (alpha > kMaxGammaShape || beta > kMaxGammaShape) {
        return Scalar::Failure(std::errc::result_out_of_range);
    }
    const auto first = GammaVariate(alpha, 1);
    if (!first || first.GetValue() == 0) {
        return first;
    }
    const auto second = GammaVariate(beta, 1);
    if (!second) {
        return second;
    }
    const auto x = first.GetValue();
    const auto y = second.GetValue();
    return Scalar::Success(x >= y ? 1 / (1 + y / x) : (x / y) / (1 + x / y));
}

/**
 * @brief Draw a Pareto sample from a uniform fraction.
 * @param alpha Positive shape.
 * @return Finite Pareto sample or an error.
 */
Scalar Generator::ParetoVariate(double alpha) noexcept {
    return Positive(alpha) ? Finite(std::exp(-std::log1p(-Random()) / alpha))
                           : Scalar::Failure(std::errc::invalid_argument);
}

/**
 * @brief Draw a Weibull sample using its inverse distribution.
 * @param scale Positive scale.
 * @param shape Positive shape.
 * @return Finite Weibull sample or an error.
 */
Scalar Generator::WeibullVariate(double scale, double shape) noexcept {
    return Positive(scale) && Positive(shape)
               ? Finite(scale * std::pow(-std::log1p(-Random()), 1 / shape))
               : Scalar::Failure(std::errc::invalid_argument);
}

/**
 * @brief Draw a circular sample with the Best-Fisher rejection procedure.
 * @param mean Center direction in radians.
 * @param concentration Nonnegative finite concentration.
 * @return Direction in [0, 2 pi) or an error.
 */
Scalar Generator::VonMisesVariate(double mean, double concentration) noexcept {
    if (!std::isfinite(mean) || !std::isfinite(concentration) || concentration < 0) {
        return Scalar::Failure(std::errc::invalid_argument);
    }
    if (concentration <= 1e-6) {
        return Scalar::Success(Random() * kTurn);
    }
    const auto center = Wrap(mean);
    const auto scaled = 0.5 / concentration;
    // Preserve r - 1 even when r itself would round to 1.
    const auto delta = scaled + scaled * scaled / (1 + std::hypot(1.0, scaled));
    for (;;) {
        const auto z           = std::cos(std::numbers::pi * Random());
        const auto denominator = (1 + z) + delta;
        const auto d           = z / denominator;
        const auto u           = Random();
        if (u < 1 - d * d || (std::isfinite(d) && u <= (1 - d) * std::exp(d))) {
            // sin²(angle / 2) = (r - 1)(1 - z) / (2(r + z)). Computing it directly
            // avoids rounding the cosine to 1 and losing a representable angle.
            const auto halfSineSquared = (delta / denominator) * ((1 - z) / 2);
            const auto angle           = 2 * std::asin(std::sqrt(std::min(halfSineSquared, 1.0)));
            return Scalar::Success(Wrap(center + (Random() >= 0.5 ? angle : -angle)));
        }
    }
}

/**
 * @brief Sample a binomial count with bounded trial reductions.
 * @param trials Number of trials.
 * @param probability Probability of a success.
 * @return Success count or a domain or numeric precision error.
 */
SampleResult<std::uint64_t> Generator::BinomialVariate(
    std::uint64_t trials,
    double        probability) noexcept {
    using Return = SampleResult<std::uint64_t>;
    if (!std::isfinite(probability) || probability < 0 || probability > 1) {
        return Return::Failure(std::errc::invalid_argument);
    }
    if (trials == 0 || probability == 0) {
        return Return::Success(0);
    }
    if (probability == 1) {
        return Return::Success(trials);
    }
    if (trials > (std::uint64_t{1} << 53)) {
        return Return::Failure(std::errc::result_out_of_range);
    }

    // Some standard libraries enumerate probabilities from the mode and compute that
    // probability by subtracting large log-gamma values. Keep both operations small.
    constexpr std::uint64_t kDirectTrials = 1024;
    const bool              reflect       = trials > kDirectTrials && probability > 0.5;
    auto                    remaining     = trials;
    auto                    chance        = reflect ? 1 - probability : probability;
    std::uint64_t           selected      = 0;
    while (remaining > kDirectTrials && chance > 0 && chance < 1) {
        // Condition on the median of the remaining independent uniforms. Its beta
        // distribution gives an exact split into two smaller uniform intervals.
        // See Devroye, Non-Uniform Random Variate Generation, section X.4.5.
        const auto rank = remaining / 2 + 1;
        const auto pivot =
            BetaVariate(static_cast<double>(rank), static_cast<double>(remaining - rank + 1));
        if (!pivot || pivot.GetValue() <= 0 || pivot.GetValue() >= 1) {
            return Return::Failure(std::errc::result_out_of_range);
        }
        const auto middle = pivot.GetValue();
        if (chance < middle) {
            remaining = rank - 1;
            chance /= middle;
        } else {
            selected += rank;
            remaining -= rank;
            chance = (chance - middle) / (1 - middle);
        }
    }
    std::binomial_distribution<std::uint64_t> distribution(remaining, chance);
    selected += distribution(*this);
    return Return::Success(reflect ? trials - selected : selected);
}

}  // namespace XOS::Common::Random
