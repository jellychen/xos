/**
 * @file reduction-rule.h
 * @brief Shares inverse elevation coefficients and knot windows across spline reductions.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_REDUCTION_RULE_H
#define TS_SOLID_NURBS_REDUCTION_RULE_H

#include "degree-span.h"
#include "removal-error.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Evaluates one Bernstein function in the N_BezEvalOneBasis order.
 * @param p Degree of the original polynomial.
 * @param index Local basis index.
 * @param t Interior parameter.
 * @return Basis value at the residual maximum.
 */
inline double ReductionBasis(unsigned p, unsigned index, double t) noexcept {
    std::array<double, 17> row{};
    row[p - index] = 1.;
    for (unsigned level = 1; level <= p; ++level) {
        for (unsigned j = p; j >= level; --j) {
            row[j] = (1. - t) * row[j] + t * row[j - 1];
        }
    }
    return row[p];
}

/**
 * @brief Precomputes mirrored inverse elevation factors and the central residual scale.
 */
struct ReductionRule {
    /**
     * @brief Original degree and absence of projective weights.
     */
    unsigned degree_;
    bool     polynomial_;

    /**
     * @brief Multipliers shared by the two halves and the residual scale.
     */
    std::array<double, 9> factor_;
    double                scale_;

    /**
     * @brief Computes N_BezDegreeReduceCoefs once for the original degree.
     * @param degree Input degree from two through sixteen.
     * @param polynomial Whether all input weights are one.
     */
    ReductionRule(unsigned degree, bool polynomial) noexcept
        : degree_(degree), polynomial_(polynomial) {
        const auto p = degree, r = (p - 1) / 2;
        for (unsigned i = 1; i <= r; ++i) {
            factor_[i] = double(p) / (p - i);
        }
        if (p % 2) {
            const double t = .5 * (1. - std::sqrt(1. / p));
            scale_         = (.5 * (p - r) / p) *
                     std::abs(ReductionBasis(p, r, t) - ReductionBasis(p, r + 1, t));
        } else {
            scale_ = ReductionBasis(p, r + 1, (r + 1.) / p);
        }
    }

    /**
     * @brief Reconstructs both halves of the lower degree polygon.
     * @param input Extracted Bezier segment.
     * @param out Receives the reduced segment with unchanged endpoints.
     * @return Native homogeneous error for this interval.
     */
    double Lower(const DegreePolygon& input, DegreePolygon& out) const noexcept {
        const auto p = degree_, r = (p - 1) / 2;
        out[0]     = input[0];
        out[p - 1] = input[p];
        for (unsigned i = 1; i <= r; ++i) {
            const auto   j     = p - 1 - i;
            const double f     = factor_[i];
            const auto   left  = f * input[i] + (1. - f) * out[i - 1];
            const auto   right = f * input[j + 1] + (1. - f) * out[j + 1];
            if (i == j) {
                out[i] = .5 * left + .5 * right;
                return scale_ * RemovalResidual(left - right, polynomial_);
            }
            out[i] = left;
            out[j] = right;
        }
        const auto middle = .5 * out[r] + .5 * out[r + 1];
        return scale_ * RemovalResidual(input[r + 1] - middle, polynomial_);
    }
};

/**
 * @brief Builds the clamped knot window used to estimate a removal error.
 * @param knots Original knots.
 * @param a Final copy of the left endpoint.
 * @param b Final copy of the right endpoint.
 * @param p Original degree.
 * @param missing Copies introduced at the left endpoint.
 * @param pass Zero-based removal pass.
 * @param first First original knot in the local support.
 * @param storage Receives at most three times the degree plus three entries.
 * @return Active knot window borrowed from storage.
 */
inline std::span<const double> ReductionWindow(
    std::span<const double> knots,
    std::size_t             a,
    std::size_t             b,
    unsigned                p,
    unsigned                missing,
    unsigned                pass,
    std::size_t             first,
    std::array<double, 51>& storage) noexcept {
    const auto stop = a + missing - p;
    const auto tail = 2 * p + 1 - (a + missing - pass - first - pass % 2);
    auto       it   = std::fill_n(storage.begin(), p + 1, knots[first]);
    it              = std::copy_n(knots.begin() + first + 1, stop - first, it);
    it              = std::fill_n(it, p - pass, knots[a]);
    it              = std::fill_n(it, tail, knots[b]);
    return {storage.begin(), it};
}

}

#endif
