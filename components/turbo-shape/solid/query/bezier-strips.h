/**
 * @file bezier-strips.h
 * @brief Decomposes weighted tensor controls one knot direction at a time.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_BEZIER_STRIPS_H
#define TS_SOLID_QUERY_BEZIER_STRIPS_H

#include "solid/surface/tensor.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Extracts Bezier strips in ascending knot order, retaining the right-hand controls.
 * @param basis Clamped input basis.
 * @param count Number of control polygons.
 * @param source Returns one original control given its knot direction and polygon indices.
 * @param emit Receives the span endpoints and temporary contiguous rows by polygon.
 * @return False for an unsupported knot sequence or a rejected strip.
 */
template <class Source, class Emit>
bool BezierStrips(const Basis& basis, std::size_t count, Source source, Emit emit) {
    const auto     knots = basis.Knots();
    const unsigned p = basis.Degree(), width = p + 1;
    if (knots.front() != knots[p] || knots.back() != knots[basis.Count()]) {
        return false;
    }
    std::vector<glm::dvec4> strip(width * count), carry(width * count);
    std::size_t             start    = p;
    unsigned                retained = 0;
    while (start < basis.Count()) {
        auto end = start + 1;
        while (end + 1 < knots.size() && knots[end] == knots[end + 1]) {
            ++end;
        }
        const auto             multiplicity = static_cast<unsigned>(end - start);
        const unsigned         extra        = p > multiplicity ? p - multiplicity : 0;
        std::array<double, 16> alpha;
        for (unsigned i = p; i > multiplicity; --i) {
            alpha[i - multiplicity - 1] =
                (knots[end] - knots[start]) / (knots[start + i] - knots[start]);
        }
        for (std::size_t line = 0; line < count; ++line) {
            auto* row = strip.data() + line * width;
            for (unsigned i = retained; i <= p; ++i) {
                row[i] = source(start - p + i, line);
            }
            for (unsigned i = 1; i <= extra; ++i) {
                const unsigned first = multiplicity + i;
                for (unsigned j = p; j >= first; --j) {
                    const double a = alpha[j - first];
                    row[j]         = a * row[j] + (1. - a) * row[j - 1];
                }
                carry[line * width + extra - i] = row[p];
            }
        }
        if (!emit(glm::dvec2(knots[start], knots[end]), std::span<const glm::dvec4>(strip))) {
            return false;
        }
        strip.swap(carry);
        retained = extra;
        start    = end;
    }
    return true;
}

}

#endif
