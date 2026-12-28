/**
 * @file mitre-samples.cc
 * @brief Optional batch evaluator for the independent Python mitre comparator.
 * @details No geometry kernel is linked. Preserve the rounding of mitres.py, including
 * the final bisection iterate and the compensated sums used by CPython 3.12 and later.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace XOS::TS::Solid::Benchmark {
namespace {

/**
 * @brief Adds three or four operands in iteration order, optionally retaining the low part.
 * @param values Rounded summands.
 * @param compensate Enable Neumaier summation.
 * @return Rounded sum.
 */
template <std::size_t N>
double Sum(const std::array<double, N>& values, bool compensate) noexcept {
    double sum = 0., correction = 0.;
    for (double value : values) {
        const double next = sum + value;
        if (compensate) {
            correction +=
                std::abs(sum) >= std::abs(value) ? (sum - next) + value : (value - next) + sum;
        }
        sum = next;
    }
    return correction != 0. && std::isfinite(correction) ? sum + correction : sum;
}

/**
 * @brief Projects a monotone sequence of cubic spans onto the reference chord.
 * @param count Pole count with three new controls per span.
 * @param poles Homogeneous rows of unit weight.
 * @param direction Fixed reference direction for both curves.
 * @param compensate Enable compensated coordinate sums.
 * @param output Space for 65 ordered XYZ triples.
 * @return False for nonmonotone or collapsed projected curves.
 */
bool Chord(
    std::size_t   count,
    const double* poles,
    const double* direction,
    bool          compensate,
    double*       output) {
    std::vector<double> positions(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* p = poles + i * 4;
        positions[i]  = Sum(
            std::array{
                (p[0] - poles[0]) * direction[0],
                (p[1] - poles[1]) * direction[1],
                (p[2] - poles[2]) * direction[2]},
            compensate);
        if (!std::isfinite(positions[i]) || (i && positions[i] < positions[i - 1])) {
            return false;
        }
    }
    if (!(positions.back() > 0.)) {
        return false;
    }
    std::copy_n(poles, 3, output);
    std::copy_n(poles + 4 * (count - 1), 3, output + 64 * 3);
    std::size_t i = 0;
    for (unsigned j = 1; j < 64; ++j) {
        const auto target = positions.back() * j / 64.;
        while (i + 3 < count && positions[i + 3] < target) {
            i += 3;
        }
        if (i + 3 >= count) {
            return false;
        }
        const auto* x   = positions.data() + i;
        double      low = 0., high = 1., t = 0., u = 0.;
        for (unsigned k = 0; k < 44; ++k) {
            t = (low + high) * .5;
            u = 1. - t;
            if (u * u * (x[0] * u + 3. * x[1] * t) + t * t * (3. * x[2] * u + x[3] * t) < target) {
                low = t;
            } else {
                high = t;
            }
        }
        for (unsigned k = 0; k < 3; ++k) {
            const auto* p = poles + 4 * i + k;
            output[3 * j + k] =
                u * u * (p[0] * u + 3. * p[4] * t) + t * t * (3. * p[8] * u + p[12] * t);
        }
    }
    return true;
}
}

/**
 * @brief Samples one validated cubic at 65 parameters and optionally 65 transverse planes.
 * @param count Number of unit-weight control points.
 * @param knots Array of count + 4 clamped knots followed by count XYZW controls.
 * @param direction Three chord components, or null to request parameter samples only.
 * @param compensate Set for CPython versions using compensated sums.
 * @param output Writable array of 195 or 390 doubles.
 * @return One on success, zero on malformed spans, projection reversal or allocation failure.
 */
extern "C" int MitreSamples(
    std::size_t   count,
    const double* knots,
    const double* direction,
    int           compensate,
    double*       output) noexcept {
    if (count < 4 || count % 3 != 1 || !knots || !output) {
        return 0;
    }
    const auto* poles = knots + count + 4;
    std::size_t i     = 3;
    for (unsigned j = 0; j <= 64; ++j) {
        const double u = (double(j) / 64.) * knots[count + 3];
        while (i + 1 < count && knots[i + 1] <= u) {
            ++i;
        }
        if (!(knots[i] < knots[i + 1])) {
            return 0;
        }
        const double s = (u - knots[i]) / (knots[i + 1] - knots[i]);
        const double t = 1. - s;
        const double a = std::pow(t, 3.), b = 3. * s * std::pow(t, 2.);
        const double c = 3. * s * s * t, d = std::pow(s, 3.);
        for (unsigned k = 0; k < 3; ++k) {
            const auto* p = poles + 4 * (i - 3) + k;
            output[3 * j + k] =
                Sum(std::array{a * p[0], b * p[4], c * p[8], d * p[12]}, compensate);
        }
    }
    try {
        return !direction || Chord(count, poles, direction, compensate, output + 195);
    } catch (...) {
        return 0;
    }
}

}
