/**
 * @file basis-rows.h
 * @brief Shares the triangular basis derivative table between curves and surfaces.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BASIS_ROWS_H
#define TS_SOLID_NURBS_BASIS_ROWS_H

#include "basis.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Keeps every nonempty end span for structural edits and interval bounds.
 * @param basis Native knot space.
 * @param t Curve parameter.
 * @param left Select the left limit at a break.
 * @return Active knot span.
 */
inline std::size_t SupportSpan(const Basis& basis, double t, bool left = false) noexcept {
    const auto knots  = basis.Knots();
    const auto degree = basis.Degree();
    const auto count  = basis.Count();
    if (t <= knots[degree]) {
        std::size_t span = degree;
        while (span + 1 < count && knots[span + 1] == knots[span]) {
            ++span;
        }
        return span;
    }
    if (t >= knots[count]) {
        auto span = count - 1;
        while (span > degree && knots[span + 1] == knots[span]) {
            --span;
        }
        return span;
    }
    return basis.Span(t, left);
}

/**
 * @brief Checks whether point and derivative evaluation use the same end intervals.
 * @param basis Native parameter space of a tensor direction.
 * @return False if the derivative would extrapolate a different polynomial at an end.
 */
[[nodiscard]] inline bool MatchingEndSpans(const Basis& basis) noexcept {
    const auto range = basis.Range();
    return basis.Span(range.x) == basis.Degree() && basis.Span(range.y) + 1 == basis.Count();
}

/**
 * @brief Accumulates a single N_BasisEval row in the supplied span.
 * @param basis Curve knot space.
 * @param span Active span.
 * @param t Interior parameter.
 * @param row Storage for degree plus one basis values.
 * @return False for a collapsed divisor.
 */
inline bool
CurveWeights(const Basis& basis, std::size_t span, double t, std::span<double> row) noexcept {
    const auto knots = basis.Knots();
    row[0]           = 1.;
    for (unsigned level = 1; level <= basis.Degree(); ++level) {
        double carry = 0.;
        for (unsigned i = 0; i < level; ++i) {
            const double right = knots[span + i + 1] - t, left = t - knots[span + i + 1 - level];
            const double width = right + left;
            if (width < 1.e-24) {
                return false;
            }
            const double previous = row[i];
            row[i]                = carry + previous * (right / width);
            carry                 = previous * (left / width);
        }
        row[level] = carry;
    }
    return true;
}

/**
 * @brief Retains only the final levels needed for the first two derivative rows.
 * @tparam Degree Runtime degree or integral constant for short scalar profiles.
 * @param knots Clamped or general knot vector.
 * @param degree Polynomial degree.
 * @param span Knot interval containing the parameter.
 * @param t Native coordinate.
 * @param rows Basis values and derivatives, scaled by falling factorials.
 * @return False if the curve path encounters an unresolved span.
 */
template <bool CurveOrder, bool Second, typename Degree>
bool FillKnotRows(
    std::span<const double>                knots,
    Degree                                 degree,
    std::size_t                            span,
    double                                 t,
    std::array<std::array<double, 17>, 3>& rows) noexcept {
#if defined(__clang__)
    // Keep inline and coalesced instantiations in SMLib multiply/add order.
#pragma clang fp contract(off)
#endif
    std::array<std::array<double, 17>, 2> widths;
    rows[0][0] = 1.;
    for (int j = 1; j <= degree; ++j) {
        const int remaining = degree - j;
        if (remaining == 0 || (Second && remaining == 1)) {
            std::copy_n(rows[0].data(), j, rows[remaining + 1].data());
        }
        double carry = 0.;
        for (int r = 0; r < j; ++r) {
            const double right = knots[span + r + 1] - t;
            const double left  = t - knots[span + 1 + r - j];
            const double width = right + left;
            if (remaining == 0 || (Second && remaining == 1)) {
                widths[remaining][r] = width;
            }
            if constexpr (CurveOrder) {
                if (std::abs(width) <= 1.e-24) {
                    return false;
                }
                const double previous = rows[0][r];
                rows[0][r]            = carry + previous * (right / width);
                carry                 = previous * (left / width);
            } else {
                const double factor = rows[0][r] / width;
                rows[0][r]          = carry + right * factor;
                carry               = left * factor;
            }
        }
        rows[0][j] = carry;
    }

    for (int r = degree; r >= 0; --r) {
        const double a     = r ? 1. / widths[0][r - 1] : 0.;
        const double b     = r < degree ? -1. / widths[0][r] : 0.;
        double       first = r ? a * rows[1][r - 1] : 0.;
        if (r < degree) {
            first += b * rows[1][r];
        }
        rows[1][r] = first * degree;
        if constexpr (Second) {
            double second = 0.;
            if (r >= 2) {
                second = a / widths[1][r - 2] * rows[2][r - 2];
            }
            if (r && r < degree) {
                second += (b - a) / widths[1][r - 1] * rows[2][r - 1];
            }
            if (r + 1 < degree) {
                second += -b / widths[1][r] * rows[2][r];
            }
            rows[2][r] = second * (degree * (degree - 1));
        }
    }
    return true;
}

/**
 * @brief Retains only the final levels needed for the first two derivative rows.
 * @param space Knot sequence and polynomial degree.
 * @param span Knot interval containing the parameter.
 * @param t Native coordinate.
 * @param rows Basis values and derivatives, scaled by falling factorials.
 * @return False if the curve path encounters an unresolved span.
 */
template <bool CurveOrder, bool Second>
bool FillShortRows(
    const Basis&                           space,
    std::size_t                            span,
    double                                 t,
    std::array<std::array<double, 17>, 3>& rows) noexcept {
    return FillKnotRows<CurveOrder, Second>(space.Knots(), int(space.Degree()), span, t, rows);
}

/**
 * @brief Fills the requested rows with the division order of the selected SMLib evaluator.
 * @param space Native knots and degree.
 * @param span Active polynomial.
 * @param t Native parameter.
 * @param order Maximum derivative through order four.
 * @param rows Zero-initialized coefficients in derivative order.
 * @return False when the curve evaluator rejects a narrow knot interval.
 */
template <bool CurveOrder>
bool FillBasisRows(
    const Basis&                           space,
    std::size_t                            span,
    double                                 t,
    unsigned                               order,
    std::array<std::array<double, 17>, 5>& rows) noexcept {
    using Row                  = std::array<double, 17>;
    const auto          knots  = space.Knots();
    const int           degree = static_cast<int>(space.Degree());
    std::array<Row, 17> table;
    table[0][0] = 1.;
    for (int level = 1; level <= degree; ++level) {
        double carry = 0.;
        for (int i = 0; i < level; ++i) {
            const double right = knots[span + i + 1] - t;
            const double left  = t - knots[span + i + 1 - level];
            table[level][i]    = right + left;
            if constexpr (CurveOrder) {
                if (std::abs(table[level][i]) <= 1.e-24) {
                    return false;
                }
                const double previous = table[i][level - 1];
                table[i][level]       = carry + previous * (right / table[level][i]);
                carry                 = previous * (left / table[level][i]);
            } else {
                const double scale = table[i][level - 1] / table[level][i];
                table[i][level]    = carry + right * scale;
                carry              = left * scale;
            }
        }
        table[level][level] = carry;
    }
    for (int i = 0; i <= degree; ++i) {
        rows[0][i] = table[i][degree];
        std::array<std::array<double, 5>, 2> work;
        work[0][0] = 1.;
        int factor = 1;
        for (int k = 1; k <= std::min(static_cast<int>(order), degree); ++k) {
            const auto& prev = work[(k - 1) % 2];
            auto&       next = work[k % 2];
            const int   base = i - k, level = degree - k;
            factor *= level + 1;
            double value = 0.;
            if (base >= 0) {
                next[0] = prev[0] / table[level + 1][base];
                value   = next[0] * table[base][level];
            }
            for (int j = std::max(1, -base); j <= std::min(k - 1, degree - i); ++j) {
                next[j] = (prev[j] - prev[j - 1]) / table[level + 1][base + j];
                value += next[j] * table[base + j][level];
            }
            if (i <= level) {
                next[k] = -prev[k - 1] / table[level + 1][i];
                value += next[k] * table[i][level];
            }
            rows[k][i] = value * factor;
        }
    }
    return true;
}
}

#endif
