/**
 * @file solve-small.h
 * @brief Shares the fixed-size SMLib factorization across surface queries.
 * @details Adapted from USD BRep SmMatrix. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_SOLVE_SMALL_H
#define TS_SOLID_NURBS_SOLVE_SMALL_H

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies the scaled row pivots of SmMatrix to a small square system.
 * @tparam Row Fixed-size row with indexed double entries.
 * @tparam N Number of equations and unknowns.
 * @param a Row-major coefficient matrix, factored locally.
 * @param rhs Right hand side.
 * @param adjusted Optional warning flag set when LU replaces a pivot below the tolerance.
 * @return Solution or no value on a missing equation or overflow.
 */
template <class Row, int N>
    requires(N >= 3 && N <= 6)
[[nodiscard]] inline std::optional<Row>
SolveRows(std::array<Row, N> a, Row rhs, bool* adjusted = nullptr) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (adjusted) {
        *adjusted = false;
    }
    constexpr double   kZero = 1.e-12;
    Row                scale;
    std::array<int, N> pivot;
    for (int i = 0; i < N; ++i) {
        double largest = 0.;
        for (int j = 0; j < N; ++j) {
            largest = std::max(largest, std::abs(a[i][j]));
        }
        if (!(largest >= kZero)) {
            return {};
        }
        scale[i] = 1. / largest;
    }
    for (int j = 0; j < N; ++j) {
        double best   = 0.;
        int    chosen = j;
        for (int i = 0; i < N; ++i) {
            for (int k = 0; k < std::min(i, j); ++k) {
                a[i][j] -= a[i][k] * a[k][j];
            }
            const double score = scale[i] * std::abs(a[i][j]);
            if (i >= j && score >= best) {
                best   = score;
                chosen = i;
            }
        }
        pivot[j] = chosen;
        if (chosen != j) {
            std::swap(a[j], a[chosen]);
            scale[chosen] = scale[j];
        }
        if (std::abs(a[j][j]) < kZero) {
            if (adjusted) {
                *adjusted = true;
            }
            a[j][j] = a[j][j] > 0. ? kZero : -kZero;
        }
        const auto inverse = 1. / a[j][j];
        for (int i = j + 1; i < N; ++i) {
            a[i][j] *= inverse;
        }
    }
    /*
     * SolveWithLUMatrix skips leading zero terms after each row permutation.
     * Evaluating them can change the sign bit of a zero right hand side.
     */
    int first = N;
    for (int i = 0; i < N; ++i) {
        std::swap(rhs[i], rhs[pivot[i]]);
        if (first == N && rhs[i] != 0.) {
            first = i;
        }
        for (int j = first; j < i; ++j) {
            rhs[i] -= a[i][j] * rhs[j];
        }
    }
    for (int i = N - 1; i >= 0; --i) {
        for (int j = i + 1; j < N; ++j) {
            rhs[i] -= a[i][j] * rhs[j];
        }
        rhs[i] /= a[i][i];
        if (!std::isfinite(rhs[i])) {
            return {};
        }
    }
    return rhs;
}

/**
 * @brief Solves the three- and four-component vector systems used by geometric queries.
 * @tparam N Number of equations and unknowns.
 * @param a Coefficients in row order.
 * @param rhs Right hand side.
 * @param adjusted Optional warning flag for a small pivot.
 * @return Solution or no value on singular input or overflow.
 */
template <int N>
    requires(N == 3 || N == 4)
[[nodiscard]] inline std::optional<glm::vec<N, double>> SolveSmall(
    std::array<glm::vec<N, double>, N> a,
    glm::vec<N, double>                rhs,
    bool*                              adjusted = nullptr) noexcept {
    return SolveRows<glm::vec<N, double>, N>(a, rhs, adjusted);
}

}

#endif
