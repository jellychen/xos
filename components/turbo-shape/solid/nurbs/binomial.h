/**
 * @file binomial.h
 * @brief Shares the Pascal triangle for Bezier elevation and verification.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BINOMIAL_H
#define TS_SOLID_NURBS_BINOMIAL_H

#include <array>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Exact binary64 binomial coefficients through twice the largest supported degree.
 */
inline constexpr auto kPascal = [] {
    std::array<std::array<double, 33>, 33> values{};
    for (unsigned i = 0; i < values.size(); ++i) {
        values[i][0] = values[i][i] = 1.;
        for (unsigned j = 1; j < i; ++j) {
            values[i][j] = values[i - 1][j - 1] + values[i - 1][j];
        }
    }
    return values;
}();

}

#endif
