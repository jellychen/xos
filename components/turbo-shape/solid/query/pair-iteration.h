/**
 * @file pair-iteration.h
 * @brief Bounded Newton steps for the four- and five-variable surface pair equations.
 * @details Adapted from NVIDIA USD BRep SmLocalSolveNd and SmExtentNd. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_PAIR_ITERATION_H
#define TS_SOLID_QUERY_PAIR_ITERATION_H

#include "solid/nurbs/solve-small.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Tracks bounds, best residual and boundary hits in native coordinate order.
 * @tparam N Four UV components and optionally a directed distance.
 */
template <int N>
    requires(N == 4 || N == 5)
class PairIteration {
public:

    /**
     * @brief Single solution, residual or Jacobian row.
     */
    using Row = std::array<double, N>;

    /**
     * @brief Unfactored dense derivative matrix with one row per equation.
     */
    using Matrix = std::array<Row, N>;

    /**
     * @brief Lower and upper parameter bounds including the optional signed coordinate.
     */
    Row low_{}, high_{};

    /**
     * @brief Returns the best accepted iterate or a permitted boundary candidate.
     * @tparam intersection Selects the short plane-intersection iteration and three-hit limit.
     * @tparam Equations Callback that fills the residual and Jacobian in one evaluation.
     * @param at Initial guess inside the parameter box.
     * @param boundary Whether the extremum search accepts a boundary termination.
     * @param evaluate Synchronous evaluator with borrowed patches.
     * @param acceptable Largest residual accepted after a stalled step or exhausted iteration.
     * @return Solved parameters, absent on invalid geometry or failed convergence.
     */
    template <bool intersection = false, class Equations>
    [[nodiscard]] std::optional<Row> Solve(
        Row              at,
        bool             boundary,
        const Equations& evaluate,
        double           acceptable = 1.e-6) const noexcept {
        constexpr double   kGoal       = intersection ? 1.e-24 : 1.e-13;
        constexpr unsigned kIterations = intersection ? 20 : 100;
        constexpr unsigned kHits       = intersection ? 3 : 8;
        Matrix             jacobian;
        Row                values;
        if (!evaluate(at, jacobian, values)) {
            return {};
        }
        auto     error   = Sum(values);
        auto     best    = at;
        auto     minimum = error;
        unsigned hits    = 0;
        bool     clamped = false;
        for (unsigned i = 0; i < kIterations && error >= kGoal; ++i) {
            for (auto& v : values) {
                v = -v;
            }
            const auto step = SolveRows<Row, N>(jacobian, values);
            if (!step) {
                break;
            }
            if (Sum(*step) < kGoal * kGoal) {
                return error < acceptable || (boundary && clamped) ? std::optional(at)
                                                                   : std::nullopt;
            }
            Row                 next;
            std::array<bool, N> exceeded{};
            double              factor = 1.;
            clamped                    = false;
            for (int j = 0; j < N; ++j) {
                const double raw = at[j] + (*step)[j];
                next[j]          = std::clamp(raw, low_[j], high_[j]);
                exceeded[j]      = std::abs(raw - next[j]) > 1.e-12;
                clamped |= exceeded[j];
                if (std::abs(raw - at[j]) > 1.e-12) {
                    factor = std::min(factor, (next[j] - at[j]) / (raw - at[j]));
                }
            }
            bool   valid = evaluate(next, jacobian, values);
            double trial = valid ? Sum(values) : 0.;
            if (clamped && factor > 0. && factor < 1. - 1.e-12) {
                Row    scaled, residual;
                Matrix other;
                for (int j = 0; j < N; ++j) {
                    const auto raw = at[j] + factor * (*step)[j];
                    scaled[j]      = std::clamp(raw, low_[j], high_[j]);
                    exceeded[j] |= std::abs(raw - scaled[j]) > 1.e-12;
                }
                /*
                 * The scaled point replaces only the residual and coordinates.
                 * Keep the derivative at the first component-wise clamp.
                 */
                if (evaluate(scaled, other, residual)) {
                    const auto score = Sum(residual);
                    if (!valid || score < trial) {
                        if (!valid) {
                            jacobian = other;
                        }
                        valid  = true;
                        trial  = score;
                        values = residual;
                        next   = scaled;
                    }
                }
            }
            if (!valid) {
                break;
            }
            if (trial < kGoal) {
                return next;
            }
            if (i > 2 && ((trial >= error && error < acceptable / 100.) ||
                          (std::abs(trial - error) < error * 1.e-6 && error > acceptable / 100.))) {
                break;
            }
            if (trial < minimum) {
                minimum = trial;
                best    = next;
            }
            double moved = 0.;
            for (int j = 0; j < N; ++j) {
                moved += std::abs(at[j] - next[j]);
                hits += exceeded[j] && std::abs((*step)[j]) > 1.e-3 * (high_[j] - low_[j]);
            }
            error = trial;
            at    = next;
            if (moved < 1.e-24) {
                break;
            }
            if (hits > kHits) {
                if (boundary) {
                    return trial <= minimum ? next : best;
                }
                break;
            }
        }
        /*
         * Restore the saved iterate only for a strictly worse residual.
         * Equally good solutions can lie on opposite sides of the box.
         */
        return minimum < acceptable ? std::optional(error > minimum ? best : at) : std::nullopt;
    }

private:

    /**
     * @brief Sums absolute components without vector reassociation.
     * @param row Residual or proposed parameter step.
     * @return One-norm in equation order.
     */
    static double Sum(const Row& row) noexcept {
        double result = 0.;
        for (double v : row) {
            result += std::abs(v);
        }
        return result;
    }
};

}

#endif
