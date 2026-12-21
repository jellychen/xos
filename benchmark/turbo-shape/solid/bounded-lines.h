/**
 * @file bounded-lines.h
 * @brief Streams the same polynomial nets and line restrictions to both test drivers.
 */

#ifndef TS_TEST_SOLID_BOUNDED_LINES_H
#define TS_TEST_SOLID_BOUNDED_LINES_H

#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <vector>

namespace LineTests {

/**
 * @brief Reads batches of queries per net, timing only the intersection calls.
 * @param prepare Constructs the backend surface once from nine U-fast XYZ controls.
 * @return Nonzero on malformed fixtures, unresolved queries or output failure.
 */
template <class Prepare>
int Bounded(Prepare prepare) {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::cout << std::setprecision(17);
    std::array<std::array<double, 3>, 9> poles;
    std::array<double, 13>               q;
    unsigned                             count;
    while (std::cin >> count) {
        for (auto& p : poles) {
            if (!(std::cin >> p[0] >> p[1] >> p[2])) {
                return 1;
            }
        }
        auto                               solve = prepare(poles);
        std::vector<std::array<double, 7>> hits;
        hits.reserve(8);
        for (unsigned i = 0; i < count; ++i) {
            for (auto& value : q) {
                if (!(std::cin >> value)) {
                    return 2;
                }
            }
            hits.clear();
            const auto then = std::chrono::steady_clock::now();
            if (!solve(q, hits)) {
                return 3;
            }
            const auto elapsed = std::chrono::steady_clock::now() - then;
            std::cout << std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
            for (const auto& hit : hits) {
                for (double value : hit) {
                    std::cout << ' ' << value;
                }
            }
            std::cout << '\n';
        }
    }
    return std::cin.eof() && std::cout ? 0 : 4;
}

}

#endif
