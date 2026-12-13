/**
 * @file triangle-fixture.h
 * @brief Shared input distribution for allocation, timing and vertex comparisons.
 */

#ifndef BENCHMARK_PICASSO_XPU_TRIANGLE_FIXTURE_H
#define BENCHMARK_PICASSO_XPU_TRIANGLE_FIXTURE_H

#include "../../../components/picasso/geometry/path.h"

#include <random>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Generate reproducible crossings, repeated vertices, holes and curved contours.
 * @param seed Independent fixture identity.
 * @return Absolute geometry with up to three subpaths.
 * @throws std::bad_alloc On command storage growth.
 */
inline Path TriangleFixture(unsigned seed) {
    std::mt19937 random(seed);
    /*
     * Select dyadic coordinates on both sides of the viewport origin.
     */
    const auto point = [&]() -> Point {
        return {double(random() % 2048) / 16 - 8, double(random() % 2048) / 16 - 8};
    };
    Path path;
    for (unsigned i = 0; i < 1 + seed % 3; ++i) {
        const auto start = point();
        path.MoveTo(start);
        for (unsigned j = 0; j < 2 + seed % 6; ++j) {
            const auto a = point(), b = point(), c = point();
            switch ((seed + i + j) % 7) {
            case 0:  path.QuadraticTo(a, b); break;
            case 1:  path.CubicTo(a, b, c); break;
            case 2:  path.LineTo(start); break;
            default: path.LineTo(a); break;
            }
        }
        if (seed % 4 != 0) {
            path.Close();
        }
    }
    return path;
}

}

#endif
