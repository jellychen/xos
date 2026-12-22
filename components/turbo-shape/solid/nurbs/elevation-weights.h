/**
 * @file elevation-weights.h
 * @brief Shares the native Bezier degree elevation table across fitting and certification.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_ELEVATION_WEIGHTS_H
#define TS_SOLID_NURBS_ELEVATION_WEIGHTS_H

#include "binomial.h"

#include <algorithm>

namespace XOS::TS::Solid {

namespace Detail {

using ElevationTable = std::array<std::array<double, 17>, 17>;

/**
 * @brief Computes the lower half and mirrors its coefficients in both indices.
 * @param p Original degree.
 * @param q Raised degree.
 * @return Bezier elevation coefficients indexed by output and input pole.
 */
[[nodiscard]] inline ElevationTable ElevationWeights(unsigned p, unsigned q) noexcept {
    constexpr auto& kChoose = kPascal;
    const auto      delta   = q - p;
    ElevationTable  table{};
    table[0][0] = table[q][p] = 1.;
    for (unsigned i = 1; i <= q / 2; ++i) {
        const double inverse = 1. / kChoose[q][i];
        for (unsigned j = i > delta ? i - delta : 0; j <= std::min(i, p); ++j) {
            const double value = inverse * kChoose[p][j] * kChoose[delta][i - j];
            table[i][j]        = value;
            if (i != q - i) {
                table[q - i][p - j] = value;
            }
        }
    }
    return table;
}
}

}

#endif
