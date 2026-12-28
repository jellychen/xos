/**
 * @file variable-reader.h
 * @brief Reads the knot and control streams of captured variable fillets.
 */

#ifndef TS_TEST_SOLID_VARIABLE_READER_H
#define TS_TEST_SOLID_VARIABLE_READER_H

#include "solid/nurbs/basis.h"

#include <iostream>
#include <glm/vec4.hpp>

namespace VariableTests {

using XOS::TS::Solid::Basis;

/**
 * @brief Reads a complete clamped or extended knot sequence.
 * @return Validated basis or no value for a malformed record.
 */
[[nodiscard]] inline std::optional<Basis> ReadBasis() {
    unsigned degree, size;
    if (!(std::cin >> degree >> size) || degree > 16 || size < 2 * (degree + 1) || size > 65536) {
        return {};
    }
    std::vector<double> knots(size);
    for (auto& knot : knots) {
        std::cin >> knot;
    }
    return std::cin ? Basis::Adopt(degree, std::move(knots)) : std::nullopt;
}

/**
 * @brief Reads native homogeneous poles with U varying fastest.
 * @param count Product of the validated basis sizes.
 * @return Ordered poles or an empty array for an oversized or incomplete record.
 */
[[nodiscard]] inline std::vector<glm::dvec4> ReadPoles(std::size_t count) {
    if (count > (1u << 20)) {
        return {};
    }
    std::vector<glm::dvec4> points(count);
    for (auto& p : points) {
        if (!(std::cin >> p.x >> p.y >> p.z >> p.w)) {
            return {};
        }
    }
    return points;
}

}

#endif
