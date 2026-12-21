/**
 * @file reduction.cc
 * @brief Reduces curve degree with native Bezier residuals and knot removal charges.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "basis-extrema.h"
#include "reduction-rule.h"

#include "solid/curve/joints.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::TS::Solid {

namespace {
using Pole    = glm::dvec4;
using Polygon = Detail::DegreePolygon;
using Knots   = std::span<const double>;

using Reduction = Detail::ReductionRule;

/**
 * @brief Maintains the reference per-span charge and its running maximum.
 */
struct Budget {
    /**
     * @brief Rolling error window. Each removal revisits at most the previous sixteen indices.
     */
    std::array<double, 17> charges_;

    /**
     * @brief Native tolerance, peak search tolerance and largest residual seen so far.
     */
    double tolerance_, search_, maximum_ = 0.;

    /**
     * @brief Status of the last native basis search, overwritten on the next segment.
     */
    bool failed_ = false;

    /**
     * @brief Accumulates one residual before testing the tolerance.
     * @param index Original span index.
     * @param value Additional error from reduction or knot removal.
     * @return True when the resulting charge still fits.
     */
    bool Charge(std::size_t index, double value) noexcept {
        const double sum = charges_[index % charges_.size()] += value;
        maximum_         = std::max(maximum_, sum);
        return sum <= tolerance_;
    }
};

/**
 * @brief Removes the temporary copies at one junction in N_CrvReduceDegreeOnce order.
 * @param knots Original knots.
 * @param a Last original copy at the junction.
 * @param b Last original copy at the next endpoint.
 * @param rule Shared degree and weight information.
 * @param missing Number of temporary insertions at the junction.
 * @param prefix Finalized output knots up to the junction.
 * @param poles Output polygon including the preceding span.
 * @param segment Current reduced polygon.
 * @param budget Receives the native error contributions.
 * @return First free output control index or zero for a rejected reduction.
 */
std::size_t Restore(
    Knots            knots,
    std::size_t      a,
    std::size_t      b,
    const Reduction& rule,
    unsigned         missing,
    Knots            prefix,
    std::span<Pole>  poles,
    Polygon&         segment,
    Budget&          budget) noexcept {
    const auto   p      = rule.degree_;
    const auto   cursor = prefix.size();
    const double start = knots[a], end = knots[b];
    std::size_t  count = cursor;
    for (unsigned pass = 0; pass < missing; ++pass) {
        /*
         * Invert insertion from both sides. The right index belongs to the current
         * segment while the left index addresses the committed polygon.
         */
        auto i = cursor - pass, j = cursor + pass;
        while (j > i + pass) {
            const auto   l     = j - cursor;
            const double x     = (end - prefix[i - 1]) / (start - prefix[i - 1]);
            const double y     = (end - prefix[j - pass - 1]) / (end - start);
            auto&        left  = poles[i - 1];
            auto&        right = segment[l];
            left               = x * left + (1. - x) * poles[i - 2];
            right              = y * right + (1. - y) * segment[l + 1];
            if (!rule.polynomial_ &&
                (left.w < .001 || left.w > 100. || right.w < .001 || right.w > 100.)) {
                return 0;
            }
            ++i;
            --j;
        }
        count                        = i - 1;
        const auto             first = a + missing - pass - (2 * p - pass + 1) / 2;
        std::array<double, 51> storage;
        const auto local = Detail::ReductionWindow(knots, a, b, p, missing, pass, first, storage);
        Detail::BasisExtrema left, right;
        const auto&          next = segment[j - cursor + 1];
        const bool           pair = j < i + pass;
        double               distance, weight = 0.;
        bool                 valid = Detail::FindBasisExtrema(local, p, p, budget.search_, left);
        if (pair) {
            /*
             * Odd passes merge the central estimates after charging the
             * difference against two neighboring basis functions.
             */
            const double x = (start - prefix[i - 2]) / (end - prefix[i - 2]);
            const double y = (start - prefix[i - 1]) / (end - prefix[i - 1]);
            weight         = x / (x + y);
            distance       = Detail::RemovalResidual(poles[i - 2] - next, rule.polynomial_);
            valid          = Detail::FindBasisExtrema(local, p + 1, p, budget.search_, right);
            const double l = weight * x, r = (1. - weight) * (1. - y);
            left.high_[0] = std::abs(l * left.high_[0]);
            for (unsigned h = 1; h <= p; ++h) {
                left.high_[h] = std::max(
                    std::abs(l * left.high_[h] - r * right.low_[h - 1]),
                    std::abs(r * right.high_[h - 1] - l * left.low_[h]));
            }
        } else {
            const double x      = (start - prefix[i - 1]) / (end - prefix[i - 1]);
            const auto   middle = x * next + (1. - x) * poles[i - 2];
            distance            = Detail::RemovalResidual(poles[i - 1] - middle, rule.polynomial_);
        }
        /*
         * A failed peak search supplies unit bounds. SMLib propagates only
         * the last search status, including an early exit on a budget check.
         */
        budget.failed_ = !valid;
        for (auto h = first; h <= a; ++h) {
            if (knots[h] != knots[h + 1] && !budget.Charge(h, distance * left.high_[h - first])) {
                return 0;
            }
        }
        if (pair) {
            poles[i - 2] = weight * next + (1. - weight) * poles[i - 2];
        }
    }
    return count;
}

/**
 * @brief Streams Bezier polygons into the smaller knot vector without an expanded spline.
 * @param curve Valid clamped input.
 * @param rule Degree and weight convention.
 * @param spans Count of nonempty parameter intervals.
 * @param budget Running error state.
 * @return The unmodified reference candidate, or no curve on failure.
 */
std::optional<Curve>
LowerCurve(const Curve& curve, const Reduction& rule, std::size_t spans, Budget& budget) {
    const auto          knots = curve.Space().Knots();
    const auto          input = curve.Controls();
    const auto          p = rule.degree_, q = p - 1;
    std::vector<double> output;
    output.reserve(knots.size() - spans - 1);
    output.resize(p, knots[p]);
    std::vector<Pole> poles(input.size() - spans);
    Polygon           current, next, reduced;
    std::copy_n(input.begin(), p + 1, current.begin());
    poles[0] = current[0];

    std::size_t count = 1, a = p;
    unsigned    previous = 0;
    while (a < input.size()) {
        auto b = a + 1;
        while (b + 1 < knots.size() && knots[b] == knots[b + 1]) {
            ++b;
        }
        const auto missing = b < input.size() ? p - unsigned(b - a) : 0u;
        if (missing) {
            Detail::SeparateDegreeSpan(knots, a, b, p, missing, current, next);
        }
        /*
         * The oldest charge sharing this slot lies outside the new support.
         * Repeated knots never contribute to Charge.
         */
        budget.charges_[a % budget.charges_.size()] = 0.;
        budget.failed_                              = false;
        if (!budget.Charge(a, rule.Lower(current, reduced))) {
            return {};
        }
        if (previous) {
            count = Restore(knots, a, b, rule, previous, output, poles, reduced, budget);
            if (!count) {
                return {};
            }
        }

        if (a != p) {
            output.insert(output.end(), q - previous, knots[a]);
        }
        for (unsigned j = previous / 2 + 1; j <= q; ++j) {
            poles[count++] = reduced[j];
        }
        if (b < input.size()) {
            std::copy_n(next.begin(), missing, current.begin());
            std::copy_n(
                input.begin() + b - p + missing, p + 1 - missing, current.begin() + missing);
        }
        a        = b;
        previous = missing;
    }
    if (budget.failed_) {
        return {};
    }
    output.insert(output.end(), p, knots.back());
    if (rule.polynomial_) {
        for (auto& h : poles) {
            h.w = 1.;
        }
    }
    auto basis = Basis::Adopt(q, std::move(output));
    if (!basis || count != poles.size()) {
        return {};
    }
    return Curve::Adopt(std::move(*basis), std::move(poles));
}

/**
 * @brief Returns the raw SMLib candidate and optionally the running error on rejection.
 * @param curve Continuous clamped curve with positive weights.
 * @param tolerance Finite nonnegative tolerance.
 * @param error Optional destination for the native residual.
 * @param failed Receives the final peak search status separately from a budget refusal.
 * @return Raw reduced curve or no value when rejected.
 */
std::optional<Curve> Attempt(const Curve& curve, double tolerance, double* error, bool& failed) {
    failed = false;
    if (error) {
        *error = 0.;
    }
    const auto p = curve.Space().Degree();
    bool       polynomial;
    if (p < 2 || !(tolerance >= 0. && std::isfinite(tolerance)) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    const auto spans = Detail::DegreeSpanCount(curve.Space());
    if (!spans) {
        return {};
    }
    /*
     * N_CrvGetMinMaxWeightsAndPts resets the final maximum radius to zero.
     * The effective rational multiplier is therefore the minimum input weight.
     */
    if (!polynomial) {
        const auto least = std::ranges::min_element(curve.Controls(), {}, &Pole::w);
        tolerance *= least->w;
    }
    const auto knots = curve.Space().Knots();
    Budget     budget{{}, tolerance, 1.e-5 * std::abs(knots.back() - knots.front())};
    auto       result = LowerCurve(curve, Reduction(p, polynomial), spans, budget);
    failed            = budget.failed_;
    if (error) {
        *error = budget.maximum_;
    }
    return result;
}
}

/**
 * @brief Applies one native reduction with the original interval error test.
 * @param curve Continuous clamped curve with positive weights.
 * @param tolerance Finite nonnegative tolerance.
 * @param error Optional destination for the maximum charged residual.
 * @return Reduced curve or no value on rejection or numerical failure.
 */
std::optional<Curve> ReduceDegreeOnce(const Curve& curve, double tolerance, double* error) {
    bool failed;
    return Attempt(curve, tolerance, error, failed);
}

/**
 * @brief Repeats native reductions and charges each accepted homogeneous error once.
 * @param curve Continuous clamped curve with positive weights.
 * @param tolerance Total native budget.
 * @return Last accepted curve or the unchanged input, or no value for invalid data.
 */
std::optional<Curve> ReduceDegree(const Curve& curve, double tolerance) {
    bool polynomial;
    if (!(tolerance >= 0. && std::isfinite(tolerance)) || !Detail::DegreeSpanCount(curve.Space()) ||
        !Detail::DegreeWeights(curve.Controls(), polynomial)) {
        return {};
    }
    std::optional<Curve> result;
    double               spent = 0.;
    while (spent < tolerance) {
        const auto& source = result ? *result : curve;
        if (source.Space().Degree() == 1) {
            break;
        }
        double error;
        bool   failed;
        auto   next = Attempt(source, tolerance - spent, &error, failed);
        if (failed) {
            return {};
        }
        if (!next) {
            break;
        }
        spent += error;
        result = std::move(next);
    }
    if (!result) {
        return curve;
    }
    return result;
}

}
