/**
 * @file basis-extrema.cc
 * @brief Evaluates one basis and brackets the peak used by degree reduction.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "basis-extrema.h"

#include "band-lu.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {

namespace {
using Knots  = std::span<const double>;
using Values = std::array<double, 3>;

/**
 * @brief Evaluates one left-closed basis in N_BasisIEval and N_BasisIDerivs order.
 * @param k Local knots starting at this basis.
 * @param degree Degree for the general path.
 * @param t Parameter in the support.
 * @param order Zero for value, one for slope only, two for all three rows.
 * @param atEnd Use the left limit at the right end of the complete domain.
 * @return Requested values indexed by derivative order.
 */
template <unsigned Degree>
Values BasisRow(Knots k, unsigned degree, double t, unsigned order, bool atEnd) noexcept {
    const unsigned p = Degree ? Degree : degree;
    /*
     * The divided differences only need the last two rows of the basis triangle.
     */
    std::array<double, Degree ? Degree + 1 : 17> row;
    Values                                       result{};
    unsigned                                     active = 0;
    for (unsigned j = 0; j <= p; ++j) {
        row[j] = atEnd ? k[j] < t && t <= k[j + 1] : k[j] <= t && t < k[j + 1];
        if (!Degree && row[j] != 0.) {
            active = j;
        }
    }
    for (unsigned level = 1; level <= p; ++level) {
        const unsigned derivative = p + 1 - level;
        /*
         * Only the final two derivative rows are consumed. Keep their
         * divided differences in registers in the native recurrence order.
         */
        if (derivative <= order) {
            const auto divide = [&](double value, unsigned j, unsigned d) {
                return value == 0. ? 0. : value / (k[j + d] - k[j]);
            };
            double a = divide(row[0], 0, level), b = divide(row[1], 1, level);
            if (derivative == 2) {
                const double c = divide(row[2], 2, level);
                a              = divide(level * (a - b), 0, p);
                b              = divide(level * (b - c), 1, p);
            }
            result[derivative] = p * (a - b);
            if (order == 1) {
                return result;
            }
        }

        double saved = row[0] == 0. ? 0. : (t - k[0]) * row[0] / (k[level] - k[0]);
        /*
         * On long rows only the entries reachable from the single active
         * degree-zero function can change. The rest stay exactly zero.
         */
        const auto first = !Degree && active > level ? active - level : 0;
        const auto last  = Degree ? p - level : std::min(p - level, active);
        for (unsigned j = first; j <= last; ++j) {
            if (row[j + 1] == 0.) {
                row[j] = saved;
                saved  = 0.;
            } else {
                const double right = k[j + level + 1], left = k[j + 1];
                const double ratio = row[j + 1] / (right - left);
                row[j]             = saved + (right - t) * ratio;
                saved              = (t - left) * ratio;
            }
        }
    }
    result[0] = row[0];
    return result;
}

/**
 * @brief Keeps commonly used short rows in registers with identical operation order.
 * @param k Local support knots.
 * @param p Degree.
 * @param t Parameter in the support.
 * @param order Zero for value, one for slope only, two for the full jet.
 * @param atEnd Use the left endpoint limit.
 * @return Requested values in increasing order.
 */
Values Evaluate(Knots k, unsigned p, double t, unsigned order, bool atEnd) noexcept {
    switch (p) {
    case 2:  return BasisRow<2>(k, p, t, order, atEnd);
    case 3:  return BasisRow<3>(k, p, t, order, atEnd);
    case 4:  return BasisRow<4>(k, p, t, order, atEnd);
    case 5:  return BasisRow<5>(k, p, t, order, atEnd);
    default: return BasisRow<0>(k, p, t, order, atEnd);
    }
}

/**
 * @brief Brackets the first negative derivative and refines the maximum as in N_BasisFindGlobalMax.
 * @param k Local support beginning at the selected index.
 * @param p Basis degree.
 * @param tol Native convergence threshold.
 * @param t Receives the parameter at convergence.
 * @param peak Receives the basis value at convergence.
 * @return True when the derivative test succeeds within the iteration limit.
 */
bool FindPeak(Knots k, unsigned p, double tol, double& t, double& peak) noexcept {
    const double end = k[p + 1], step = (end - k[0]) / (10 * p);
    /*
     * During consecutive removals SMLib keeps the original logical size
     * until compaction. The endpoint derivative depends on that size.
     */
    const bool finalSupport = k.size() <= 2 * p + 2;
    double     left = k[0], right = left;
    while (right < end) {
        left  = right;
        right = std::min(right + step, end);
        /*
         * A sub-ulp scan step cannot advance the reference loop.
         */
        if (!(right > left)) {
            return false;
        }
        if (Evaluate(k, p, right, 1, finalSupport && right == k.back())[1] < 0.) {
            break;
        }
    }
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        t = .5 * (left + right);
        for (unsigned iteration = 0; iteration < 20; ++iteration) {
            const auto jet = Evaluate(k, p, t, 2, finalSupport && t == k.back());
            if (std::abs(jet[1]) < tol && jet[0] > tol) {
                peak = jet[0];
                return true;
            }
            if (!SafeQuotient(jet[1], jet[2])) {
                return false;
            }
            t -= jet[1] / jet[2];
            if (t <= k[0] || t >= end) {
                break;
            }
        }

        const double delta = (right - left) / 10.;
        right              = left;
        for (unsigned j = 0; j < 10; ++j) {
            left = right;
            right += delta;
            /*
             * The refinement scan can exceed the right domain by one rounding
             * step. N_KnotVectorIsParamOutOfBounds rejects that derivative.
             */
            if (right > k.back()) {
                return false;
            }
            if (Evaluate(k, p, right, 1, finalSupport && right == k.back())[1] < 0.) {
                break;
            }
        }
    }
    return false;
}
}

/**
 * @brief Evaluates N_BasisFindGlobalMax with the single-removal fallback.
 * @param knots Clamped working sequence.
 * @param index Active basis.
 * @param degree Original degree.
 * @param tolerance Convergence threshold.
 * @param failed Optional output for the native status before fallback.
 * @return Peak or one if the native search fails.
 */
double BasisMaximum(
    Knots    knots,
    unsigned index,
    unsigned degree,
    double   tolerance,
    bool*    failed) noexcept {
    if (failed) {
        *failed = false;
    }
    if (degree < 2 || degree > 16 || knots.size() < degree + 2 ||
        index > knots.size() - degree - 2) {
        return 1.;
    }
    const auto k = knots.subspan(index);
    if (k[1] == k[degree]) {
        return 1.;
    }
    double     t, peak;
    const bool ok = FindPeak(k, degree, tolerance, t, peak);
    if (failed) {
        *failed = !ok;
    }
    return ok ? peak : 1.;
}

/**
 * @brief Locates the maximum and reuses endpoint evaluations on adjacent spans.
 * @param knots Working knots for the removal.
 * @param index Basis index in the working sequence.
 * @param degree Original curve degree.
 * @param tolerance Native search tolerance.
 * @param result Receives the active ranges.
 * @return True for a single repeated peak or a converged numerical search.
 */
bool FindBasisExtrema(
    Knots         knots,
    unsigned      index,
    unsigned      degree,
    double        tolerance,
    BasisExtrema& result) noexcept {
    const auto p = degree;
    if (p < 1 || p > 16 || knots.size() < p + 2 || index > knots.size() - p - 2) {
        return false;
    }
    const auto k = knots.subspan(index);
    if (p == 1) {
        result.low_[0] = result.low_[1] = 0.;
        result.high_[0] = result.high_[1] = 1.;
        return true;
    }
    if (k[1] == k[p]) {
        std::fill_n(result.low_.begin(), p + 1, 1.);
        std::fill_n(result.high_.begin(), p + 1, 1.);
        result.low_[0] = k[0] == k[1];
        result.low_[p] = k[p] == k[p + 1];
        return true;
    }

    double t, peak;
    if (!FindPeak(k, p, tolerance, t, peak) || !(t >= k[0] && t < k[p + 1])) {
        std::fill_n(result.low_.begin(), p + 1, 0.);
        std::fill_n(result.high_.begin(), p + 1, 1.);
        return false;
    }
    /*
     * N_BasisIEval uses endpoint interpolation, unlike its derivative variant.
     */
    const auto value = [&](double u) {
        if (u == knots[p]) {
            return index == 0 ? 1. : 0.;
        }
        if (u == knots[knots.size() - p - 1]) {
            return k.size() == p + 2 ? 1. : 0.;
        }
        return Evaluate(k, p, u, 0, false)[0];
    };
    double left = value(k[0]);
    for (unsigned i = 0; i <= p; ++i) {
        const double right = k[i] == k[i + 1] ? left : value(k[i + 1]);
        if (t >= k[i + 1]) {
            result.low_[i]  = left;
            result.high_[i] = right;
        } else if (t < k[i]) {
            result.low_[i]  = right;
            result.high_[i] = left;
        } else {
            result.low_[i]  = std::min(left, right);
            result.high_[i] = peak;
        }
        left = right;
    }
    return true;
}

}
