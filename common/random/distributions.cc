/**
 * @file distributions.cc
 * @brief Implements continuous and discrete probability distributions.
 */

#include "generator.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

namespace XOS::Common::Random {
namespace {

using Scalar         = SampleResult<double>;
constexpr auto kTurn = 2 * std::numbers::pi;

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
    const auto r      = scaled + std::hypot(1.0, scaled);
    if (r == 1) {
        return Scalar::Success(center);
    }
    for (;;) {
        const auto z = std::cos(std::numbers::pi * Random());
        const auto d = z / (r + z);
        const auto u = Random();
        if (u < 1 - d * d || u <= (1 - d) * std::exp(d)) {
            const auto q      = 1 / r;
            const auto cosine = std::clamp((q + z) / (1 + q * z), -1.0, 1.0);
            const auto angle  = std::acos(cosine);
            return Scalar::Success(Wrap(center + (Random() >= 0.5 ? angle : -angle)));
        }
    }
}

/**
 * @brief Sample a binomial count, using exact constants for degenerate inputs.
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
    std::binomial_distribution<std::uint64_t> distribution(trials, probability);
    return Return::Success(distribution(*this));
}

}  // namespace XOS::Common::Random
