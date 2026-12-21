/**
 * @file line-jets.h
 * @brief Feeds identical weighted control nets and native coordinates to both evaluators.
 */

#ifndef TS_TEST_SOLID_LINE_JETS_H
#define TS_TEST_SOLID_LINE_JETS_H

#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <vector>

namespace LineTests {

/**
 * @brief Builds a clamped sequence with a double knot for higher degrees.
 * @param degree Polynomial degree.
 * @return Knot vector on the unit interval.
 */
inline std::vector<double> Knots(unsigned degree) {
    std::vector<double> values(degree + 1, 0.);
    values.insert(values.end(), {.25, .5, .75});
    if (degree > 1) {
        values.insert(values.begin() + degree + 2, .5);
    }
    values.insert(values.end(), degree + 1, 1.);
    return values;
}

/**
 * @brief Reads batches of UV pairs and prints complete first and second derivative records.
 * @param prepare Builds a query callable for one surface.
 * @return Nonzero on malformed input or evaluator failure.
 */
template <class Prepare>
int Jets(const Prepare& prepare) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    unsigned p, q, count;
    while (std::cin >> p >> q >> count) {
        if (!p || !q || p > 16 || q > 16) {
            return 1;
        }
        auto                               a = Knots(p), b = Knots(q);
        const auto                         width = a.size() - p - 1, height = b.size() - q - 1;
        std::vector<std::array<double, 4>> poles(width * height);
        for (unsigned i = 0; i < width; ++i) {
            for (unsigned j = 0; j < height; ++j) {
                const double weight   = .5 + ((i * 73 + j * 19) % 37) / 32.;
                poles[i * height + j] = {
                    i * weight, j * weight, weight * ((i * 7 + j * 5) % 17) / 16., weight};
            }
        }
        auto evaluate = prepare(p, q, a, b, poles);
        for (unsigned i = 0; i < count; ++i) {
            double   u, v;
            unsigned order;
            if (!(std::cin >> u >> v >> order) || (order != 1 && order != 2)) {
                return 1;
            }
            const auto start = std::chrono::steady_clock::now();
            const auto jet   = evaluate(u, v, order == 2);
            const auto dt    = std::chrono::steady_clock::now() - start;
            std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(dt).count();
            for (unsigned k = 0; k < (order == 2 ? 6u : 3u); ++k) {
                const auto& point = jet[k];
                std::cout << ' ' << point.x << ' ' << point.y << ' ' << point.z;
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() ? 0 : 1;
}

}

#endif
