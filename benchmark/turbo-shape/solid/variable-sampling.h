/**
 * @file variable-sampling.h
 * @brief Compares independently evaluated swept bands at identical physical heights.
 */

#ifndef TS_TEST_SOLID_VARIABLE_SAMPLING_H
#define TS_TEST_SOLID_VARIABLE_SAMPLING_H

#include <cmath>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace VariableTests {

/**
 * @brief Selects a parameter grid or the axial midline of a monotone split sweep.
 */
enum class Sampling {
    GRID,
    DENSE,
    MIDLINE
};

/**
 * @brief Samples the transverse midpoint by inverting its axial coordinate.
 * @param point Evaluator at a normalized longitudinal parameter.
 * @param low Lower physical height of the strip.
 * @param high Upper physical height of the strip.
 */
template <class Evaluator>
void Midline(Evaluator point, double low, double high) {
    std::cout << " midline";
    double start = 0.;
    for (unsigned i = 1; i < 1024; ++i) {
        const double z = std::lerp(low, high, double(i) / 1024);
        double       a = start, b = 1.;
        for (unsigned step = 0; step < 52; ++step) {
            const double mid = std::midpoint(a, b);
            if (point(mid)[2] < z) {
                a = mid;
            } else {
                b = mid;
            }
        }
        start        = std::midpoint(a, b);
        const auto p = point(start);
        if (!(std::abs(p[2] - z) <= 1.e-10)) {
            throw std::runtime_error("midline height mismatch");
        }
        std::cout << ' ' << p[0] << ' ' << p[1] << ' ' << p[2];
    }
}

}

#endif
