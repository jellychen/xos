/**
 * @file arc-stationary.cc
 * @brief SOLID-009. Check lengths against independent polynomial integration and chord sums.
 */

#include "solid/curve/measure.h"

#include <glm/geometric.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Constructs the three cubic Bezier pieces with a repeated stationary join.
 * @param y Height of the join at parameter two thirds.
 * @return Clamped spline with two triple knots.
 */
Curve Fixture(double y) {
    constexpr double a = 1. / 3., b = 2. / 3.;
    return Curve::FromEuclidean(
               Basis::Adopt(
                   3,
                   {
                       0, 0, 0, 0, a, a, a, b, b, b, 1, 1, 1, 1
    })
                   .value(),
               {{1, 10, 0, 1},
                {3, 7, 0, 1},
                {7, 5.5, 0, 1},
                {7, 10, 0, 1},
                {7, 13, 0, 1},
                {9, y, 0, 1},
                {9, y, 0, 1},
                {9, 10, 0, 1},
                {7, 10, 0, 1},
                {7, 5.5, 0, 1}})
        .value();
}

/**
 * @brief Integrates each polynomial's derivative using a fixed composite Simpson rule.
 * @param curve Forward unweighted fixture.
 * @param range Forward parameter range.
 * @return Independent length without any kernel evaluation or quadrature calls.
 */
double Reference(const Curve& curve, glm::dvec2 range) {
    constexpr int steps = 8192;
    double        total = 0.;
    for (int j = 0; j < 3; ++j) {
        const auto lo = std::max(0., range.x * 3. - j), hi = std::min(1., range.y * 3. - j);
        if (!(hi > lo)) {
            continue;
        }
        const auto       p = curve.Controls().subspan(3 * j, 4);
        const glm::dvec3 a(p[1] - p[0]), b(p[2] - p[1]), c(p[3] - p[2]);
        const auto       speed = [&](double t) {
            const double s = 1. - t;
            return 3. * glm::length(s * s * a + 2. * s * t * b + t * t * c);
        };
        const auto h   = (hi - lo) / steps;
        double     sum = speed(lo) + speed(hi);
        for (int i = 1; i < steps; ++i) {
            sum += (i % 2 ? 4. : 2.) * speed(lo + i * h);
        }
        total += sum * h / 3.;
    }
    return total;
}

/**
 * @brief Reproduces the editor's lower bound directly from the positions.
 * @param curve Original or reversed fixture.
 * @return Sum of 30000 consecutive chord lengths.
 */
double Chords(const Curve& curve) {
    auto   previous = curve.Point(0.).value();
    double sum      = 0.;
    for (int i = 1; i <= 30000; ++i) {
        const auto p = curve.Point(i / 30000.).value();
        sum += glm::distance(previous, p);
        previous = p;
    }
    return sum;
}

/**
 * @brief Checks both orientations, physical trims and additivity across stationary ends.
 * @param y Join height, exact or one ULP below ten.
 */
void Check(double y) {
    const auto curve   = Fixture(y);
    const auto reverse = curve.ReversedChecked().value();
    const auto length = ArcLength(curve).value(), back = ArcLength(reverse).value();
    const auto lower = Chords(curve), other = Chords(reverse);
    std::printf(
        "%.17g,%.17g,%.17g,%.17g,%.17g,%.17g\n",
        y,
        length,
        back,
        lower,
        other,
        Reference(curve, {0., 1.}));
    if (length < lower || back < other || ArcLength(curve, glm::dvec2(.8, .1)) ||
        ArcLength(curve, glm::dvec2(.2, .2)).value() != 0.) {
        throw std::runtime_error("chord bound or invalid range");
    }
    constexpr double                     a = 1. / 3., b = 2. / 3.;
    constexpr std::array<glm::dvec2, 10> ranges{
        {{0., 1.},
         {0., a},
         {a, b},
         {b, 1.},
         {.1, .9},
         {.3, .72},
         {.4, b},
         {b, .8},
         {.61, .71},
         {.02, .56}}
    };
    double parts = 0.;
    for (std::size_t i = 0; i < ranges.size(); ++i) {
        const auto range    = ranges[i];
        const auto expected = Reference(curve, range);
        const auto segment  = curve.Segment(range.x, range.y).value();
        const auto forward  = ArcLength(curve, range).value();
        const auto backward = ArcLength(reverse, glm::dvec2(1. - range.y, 1. - range.x)).value();
        const auto trimmed  = ArcLength(segment).value();
        for (auto value : {forward, backward, trimmed}) {
            if (!(std::abs(value - expected) <= 1.e-10 * std::max(1., expected))) {
                std::fprintf(
                    stderr, "[%.17g,%.17g] %.17g vs %.17g\n", range.x, range.y, value, expected);
                throw std::runtime_error("incorrect arc length");
            }
        }
        if (i >= 1 && i <= 3) {
            parts += forward;
        }
    }
    if (std::abs(parts - length) > 1.e-10 * length) {
        throw std::runtime_error("nonadditive length");
    }
}

}

int main() {
    std::puts("join_y,forward,reverse,chord_forward,chord_reverse,simpson");
    Check(std::nextafter(10., 0.));
    Check(10.);
}
