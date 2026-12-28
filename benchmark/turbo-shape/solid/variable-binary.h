/**
 * @file variable-binary.h
 * @brief Reads the binary polynomial observations used by the rolling surface probes.
 */

#ifndef TS_TEST_VARIABLE_BINARY_H
#define TS_TEST_VARIABLE_BINARY_H

#include "solid/curve/curve.h"

#include <cstdio>
#include <cstdlib>

namespace VariableTests {
using namespace XOS::TS::Solid;

/** @brief Reads one scalar from the paired native observer. */
template <class T>
T Read() {
    T x;
    if (std::fread(&x, sizeof(x), 1, stdin) != 1) {
        std::abort();
    }
    return x;
}

/** @brief Restores a polynomial curve without changing its parameterization. */
inline Curve Profile() {
    const auto n = Read<unsigned>(), degree = Read<unsigned>();
    if (n > Basis::MaxKnots() || degree > Basis::MaxDegree()) {
        std::abort();
    }
    std::vector<double> knots(n + degree + 1);
    for (auto& t : knots) {
        t = Read<double>();
    }
    std::vector<glm::dvec4> controls(n);
    for (auto& p : controls) {
        p = {Read<double>(), Read<double>(), Read<double>(), 1.};
    }
    return Curve::Adopt(Basis::Adopt(degree, std::move(knots)).value(), std::move(controls))
        .value();
}

}

#endif
