/**
 * @file solve-three.h
 * @brief Shares the three-equation SMLib factorization across surface queries.
 * @details Adapted from USD BRep SmMatrix. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_SOLVE_THREE_H
#define TS_SOLID_NURBS_SOLVE_THREE_H

#include "homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies the scaled row pivots of SmMatrix to a fixed three-by-three system.
 * @param a Row-major coefficient matrix, factored locally.
 * @param rhs Right hand side.
 * @param adjusted Optional warning flag set when LU replaces a pivot below the tolerance.
 * @return Solution or no value on a missing equation or overflow.
 */
[[nodiscard]] inline std::optional<glm::dvec3>
SolveThree(std::array<glm::dvec3, 3> a, glm::dvec3 rhs, bool* adjusted = nullptr) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    if (adjusted) {
        *adjusted = false;
    }
    constexpr double   kZero = 1.e-12;
    glm::dvec3         scale;
    std::array<int, 3> pivot;
    for (int i = 0; i < 3; ++i) {
        const auto row     = glm::abs(a[i]);
        const auto largest = std::max({row.x, row.y, row.z});
        if (!(largest >= kZero)) {
            return {};
        }
        scale[i] = 1. / largest;
    }
    for (int j = 0; j < 3; ++j) {
        double best   = 0.;
        int    chosen = j;
        for (int i = 0; i < 3; ++i) {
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
        for (int i = j + 1; i < 3; ++i) {
            a[i][j] *= inverse;
        }
    }
    /*
     * SolveWithLUMatrix skips leading zero terms after each row permutation.
     * Evaluating them can change the sign bit of a zero right hand side.
     */
    int first = 3;
    for (int i = 0; i < 3; ++i) {
        std::swap(rhs[i], rhs[pivot[i]]);
        if (first == 3 && rhs[i] != 0.) {
            first = i;
        }
        for (int j = first; j < i; ++j) {
            rhs[i] -= a[i][j] * rhs[j];
        }
    }
    for (int i = 2; i >= 0; --i) {
        for (int j = i + 1; j < 3; ++j) {
            rhs[i] -= a[i][j] * rhs[j];
        }
        rhs[i] /= a[i][i];
    }
    return Finite(rhs) ? std::optional(rhs) : std::nullopt;
}

}

#endif
