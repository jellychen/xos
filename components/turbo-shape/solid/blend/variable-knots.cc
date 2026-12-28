/**
 * @file variable-knots.cc
 * @brief Preserves independent knot values during cubic skin refinement.
 * @details Adapted from N_MergeKnotVectors in SMLib. See solid/NOTICE.
 */

#include "variable-knots.h"

#include <cmath>

namespace XOS::TS::Solid::Detail {
namespace {

/**
 * @brief Consumes one exact knot run without crossing the final clamp.
 * @param knots Validated cubic basis with four terminal copies.
 * @param index Index of the first remaining knot, advanced past the run.
 * @return Multiplicity of this knot or one at the terminal sentinel.
 */
std::size_t Consume(std::span<const double> knots, std::size_t& index) noexcept {
    const auto first = index;
    do {
        ++index;
    } while (index < knots.size() - 4 && knots[index] == knots[first]);
    return index - first;
}

}

bool VariableInsertions(
    std::span<const double> inside,
    std::span<const double> rail,
    std::vector<double>&    inner,
    std::vector<double>&    outer) {
    if (&inner == &outer || inside.size() < 8 || rail.size() < 8 ||
        inside.front() != rail.front() || inside.back() != rail.back() ||
        !(inside.front() < inside.back())) {
        return false;
    }
    const auto tolerance = 1.e-12 * (inside.back() - inside.front());
    // Each insertion consumes an unmatched copy in the opposite row.
    inner.resize(rail.size() - 8);
    outer.resize(inside.size() - 8);
    const auto  end = inside.size() - 4, last = rail.size() - 4;
    std::size_t i = 4, j = 4, m = 0, n = 0;
    while (i < end || j < last) {
        const auto a = inside[i], b = rail[j];
        // Tolerance pairs runs. Only exact equality determines their lengths.
        const bool match = std::abs(a - b) < tolerance;
        const auto left  = match || a < b ? Consume(inside, i) : 0;
        const auto right = match || b < a ? Consume(rail, j) : 0;
        if (i > end || j > last || (!left && !right)) {
            return false;
        }
        for (auto k = left; k < right; ++k) {
            inner[m++] = b;
        }
        for (auto k = right; k < left; ++k) {
            outer[n++] = a;
        }
    }
    inner.resize(m);
    outer.resize(n);
    return true;
}

}
