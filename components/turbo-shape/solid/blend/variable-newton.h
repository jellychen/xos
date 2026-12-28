/**
 * @file variable-newton.h
 * @brief Iterates the bounded intersection systems without heap workspace.
 * @details Adapted from SMLib SmLocalSolveNd and SmExtentNd. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_NEWTON_H
#define TS_SOLID_BLEND_VARIABLE_NEWTON_H

#include "variable-system.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Parameters at termination, including the best rejected candidate for diagnostics.
 */
template <std::size_t N>
struct VariableRoot {
    /* Parameters in the evaluator's equation order. */
    std::array<double, N> parameters_;
    /* Only accepted parameters may be used to construct a station. */
    bool accepted_;
};

using VariableSolution = VariableRoot<5>;

/**
 * @brief Solves a boundary intersection with step cutting or an interior rolling-sphere step.
 * @param current Predicted parameters.
 * @param lower Inclusive lower bounds in the same parameter order.
 * @param upper Inclusive upper bounds in the same parameter order.
 * @param tolerance Maximum acceptable absolute residual sum for a partial solve.
 * @param evaluate Returns the system at the requested parameters or no value on failure.
 * @return Final parameters and acceptance state, or no result for an invalid evaluation.
 */
template <std::size_t N, bool Normalize = false, class Evaluate>
    requires(N == 3 || (N == 5 && !Normalize))
[[nodiscard]] std::optional<VariableRoot<N>> SolveVariableRoot(
    std::array<double, N>        current,
    const std::array<double, N>& lower,
    const std::array<double, N>& upper,
    double                       tolerance,
    Evaluate&&                   evaluate) {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    using Row                      = std::array<double, N>;
    constexpr bool     kBoundary   = N == 3;
    constexpr unsigned kIterations = Normalize ? 100 : (kBoundary ? 20 : 30);
    constexpr unsigned kHits       = Normalize ? 5 : (kBoundary ? 6 : 8);
    constexpr double   kZero       = 1.e-12;
    constexpr double   kDesired    = kBoundary ? kZero / 10. : 1.e-24;
    const auto         norm        = [](const Row& values) {
        double sum = 0.;
        for (double v : values) {
            sum += std::abs(v);
        }
        return sum;
    };
    if (!(tolerance > 0.) || !std::isfinite(tolerance)) {
        return {};
    }
    for (unsigned i = 0; i < N; ++i) {
        if (!(lower[i] <= upper[i]) || !std::isfinite(current[i])) {
            return {};
        }
    }
    auto system = evaluate(current);
    if (!system) {
        return {};
    }
    double error = norm(system->residual_);
    if (!std::isfinite(error)) {
        return {};
    }
    if (system->converged_ || error < kDesired) {
        return VariableRoot<N>{current, true};
    }

    /* Retain the seed even if every trial is worse. */
    auto     best    = current;
    auto     minimum = error;
    unsigned hits    = 0;
    for (unsigned iteration = 0; iteration < kIterations; ++iteration) {
        const auto step = system->Increment();
        if (!step) {
            break;
        }
        if (norm(*step) < kDesired * kDesired) {
            return VariableRoot<N>{current, error < tolerance};
        }

        /*
         * Each exceeded coordinate counts at most once per iteration. Compute
         * the scaling ratio from rounded coordinates, not from the raw step.
         */
        Row      next;
        unsigned clipped = 0;
        double   candidate;
        for (double scale = 1.;;) {
            double ratio     = 1.;
            clipped          = 0;
            const auto clamp = [&](unsigned i, double value) {
                const auto bounded = std::clamp(value, lower[i], upper[i]);
                if (std::abs(value - bounded) > kZero) {
                    clipped |= 1u << i;
                }
                return bounded;
            };
            for (unsigned i = 0; i < N; ++i) {
                const auto trial = current[i] + scale * (*step)[i];
                if (!std::isfinite(trial)) {
                    return {};
                }
                next[i]          = clamp(i, trial);
                const auto delta = trial - current[i];
                if (std::abs(delta) > kZero) {
                    ratio = std::min(ratio, (next[i] - current[i]) / delta);
                }
            }
            system = evaluate(next);
            if (!system) {
                return {};
            }
            candidate = norm(system->residual_);
            if (!std::isfinite(candidate)) {
                return {};
            }
            if (clipped && ratio > 0. && ratio < 1. - kZero) {
                Row scaled;
                for (unsigned i = 0; i < N; ++i) {
                    scaled[i] = clamp(i, current[i] + ratio * (scale * (*step)[i]));
                }
                const auto other = evaluate(scaled);
                if (!other) {
                    return {};
                }
                const auto reduced = norm(other->residual_);
                if (!std::isfinite(reduced)) {
                    return {};
                }

                /*
                 * SolveIt replaces only the guess and residual. The unscaled
                 * trial supplies both the Jacobian and the convergence flag.
                 */
                if (reduced < candidate) {
                    next              = scaled;
                    system->residual_ = other->residual_;
                    candidate         = reduced;
                }
            }
            if (system->converged_ || candidate < kDesired) {
                return VariableRoot<N>{next, true};
            }
            if constexpr (kBoundary && !Normalize) {
                if (candidate >= error && error > tolerance && std::abs(scale) > .0001) {
                    scale /= 10.;
                    if (scale > 0. && scale < .001) {
                        scale = -1.;
                    }
                    continue;
                }
            }
            break;
        }
        const double close = tolerance / 100.;
        if (iteration > 2 && ((candidate >= error && error < close) ||
                              (std::abs(candidate - error) < error * 1.e-6 && error > close))) {
            break;
        }
        if (candidate < minimum) {
            minimum = candidate;
            best    = next;
        }
        double travel = 0.;
        for (unsigned i = 0; i < N; ++i) {
            travel += std::abs(current[i] - next[i]);
            if ((clipped & (1u << i)) && std::abs((*step)[i]) > 1.e-3 * (upper[i] - lower[i])) {
                ++hits;
            }
        }
        current = next;
        error   = candidate;
        if (travel < kDesired || hits > kHits) {
            break;
        }
    }

    /* Re-evaluation restores the evaluator's offsets at the selected solution. */
    if (error > minimum) {
        if (!evaluate(best)) {
            return {};
        }
        current = best;
        error   = minimum;
    }
    return VariableRoot<N>{current, error < kDesired || error < tolerance};
}

/**
 * @brief Solves one rolling-sphere step with the native 30-iteration and eight-hit limits.
 * @param current Initial UV pairs and spine parameter from the predictor.
 * @param lower Inclusive lower bounds in the same parameter order.
 * @param upper Inclusive upper bounds in the same parameter order.
 * @param tolerance Maximum acceptable absolute residual sum for a partial solve.
 * @param evaluate Returns the system at the requested parameters or no value on failure.
 * @return Final parameters and acceptance state, or no result for an invalid evaluation.
 */
template <class Evaluate>
[[nodiscard]] std::optional<VariableSolution> SolveVariableStep(
    VariableSystem::Row        current,
    const VariableSystem::Row& lower,
    const VariableSystem::Row& upper,
    double                     tolerance,
    Evaluate&&                 evaluate) {
    return SolveVariableRoot<5>(current, lower, upper, tolerance, evaluate);
}

}

#endif
