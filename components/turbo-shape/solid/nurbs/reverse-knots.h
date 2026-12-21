/**
 * @file reverse-knots.h
 * @brief Reflects a complete knot sequence in the original outer parameter interval.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_REVERSE_KNOTS_H
#define TS_SOLID_NURBS_REVERSE_KNOTS_H

#include "basis-rows.h"

#include <span>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies the endpoint substitutions and arithmetic order of NI_ReverseKnots.
 * @param knots Full input vector, including knots beyond the active interval.
 * @return Raw reflected values before checking representability or multiplicity.
 */
[[nodiscard]] inline std::vector<double> ReverseKnots(std::span<const double> knots) {
    if (knots.empty()) {
        return {};
    }
    const double        low = knots.front(), high = knots.back(), sum = low + high;
    std::vector<double> result;
    result.reserve(knots.size());

    // Subtracting even an exact endpoint from the rounded sum can move the boundary.
    for (auto i = knots.size(); i > 0; --i) {
        const double value = knots[i - 1];
        result.push_back(value == high ? low : value == low ? high : sum - value);
    }
    return result;
}

/**
 * @brief Reflects one space and optionally checks support before allocating new controls.
 * @param basis Original spline direction.
 * @param checked Require distinct spans and consistent endpoint evaluation on both sides.
 * @return Reflected basis or no value on invalid or unsafe output.
 */
[[nodiscard]] inline std::optional<Basis> ReverseBasis(const Basis& basis, bool checked) {
    const auto source   = basis.Knots();
    auto       reversed = Basis::Adopt(basis.Degree(), ReverseKnots(source));
    if (!checked || !reversed) {
        return reversed;
    }
    if (!MatchingEndSpans(basis) || !MatchingEndSpans(*reversed)) {
        return {};
    }

    // A rounded subtraction can erase a span without exceeding the multiplicity limit.
    const auto knots = reversed->Knots();
    for (std::size_t i = 1; i < knots.size(); ++i) {
        const auto j = knots.size() - i;
        if (knots[i] == knots[i - 1] && source[j] != source[j - 1]) {
            return {};
        }
    }
    return reversed;
}

}

#endif
